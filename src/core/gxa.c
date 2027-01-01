/* Copyright (c) 2013-2026 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include <mgba/core/core.h>

#if defined(ENABLE_VFS) && defined(ENABLE_DIRECTORIES)

#include <mgba/core/log.h>
#include <mgba/internal/gba/gxa.h>
#ifdef M_CORE_GB
#include <mgba/internal/gb/gb.h>
#endif
#ifdef M_CORE_GBA
#include <mgba/internal/gba/gba.h>
#endif
#include <mgba-util/vfs.h>

mLOG_DECLARE_CATEGORY(GXA);
mLOG_DEFINE_CATEGORY(GXA, "GXA", "core.gxa");

struct GXATarget {
	struct GXA** slot;
	const void* rom;
	size_t pristineSize;
	size_t size; // differs from pristineSize once a patch resized the ROM
};

static bool _target(struct mCore* core, struct GXATarget* out) {
	switch (core->platform(core)) {
#ifdef M_CORE_GBA
	case mPLATFORM_GBA: {
		struct GBA* gba = core->board;
		*out = (struct GXATarget) { &gba->gxa, gba->memory.rom, gba->pristineRomSize, gba->memory.romSize };
		return true;
	}
#endif
#ifdef M_CORE_GB
	case mPLATFORM_GB: {
		struct GB* gb = core->board;
		*out = (struct GXATarget) { &gb->gxa, gb->memory.rom, gb->pristineRomSize, gb->memory.romSize };
		return true;
	}
#endif
	default:
		return false;
	}
}

static enum GXAMatch _match(const struct GXATarget* target, const struct GXAPack* pack) {
	enum GXAMatch match = GXAPackMatch(pack, target->rom, target->pristineSize);
	if (target->size != target->pristineSize && match != GXA_MATCH_SHA1 && match != GXA_MATCH_VERSION) {
		enum GXAMatch patched = GXAPackMatch(pack, target->rom, target->size);
		if (patched != GXA_MATCH_NONE) {
			return patched;
		}
	}
	return match;
}

static bool _isPack(const char* name, size_t length) {
	return length > 4 && !strcasecmp(&name[length - 4], ".gxa");
}

static bool _add(const struct GXATarget* target, struct VFile* vf, const char* name) {
	struct GXAPack* pack = GXAPackOpen(vf);
	if (!pack) {
		mLOG(GXA, WARN, "%s is not a valid pack", name);
		return false;
	}
	if (_match(target, pack) == GXA_MATCH_NONE) {
		mLOG(GXA, WARN, "%s is for another ROM", name);
	} else if (!GXAAddPack(*target->slot, pack)) {
		mLOG(GXA, WARN, "%s has tracks of a pack already loaded, or %i packs are", name, GXA_PACKS);
	} else {
		mLOG(GXA, INFO, "Loaded %s", name);
		return true;
	}
	GXAPackClose(pack);
	return false;
}

// Packs under any name. The player did not pair these, so only a full match counts, and the ROM's own SHA-1 goes first.
static int _addOthers(const struct GXATarget* target, struct VDir* dir) {
	struct GXAPack* byVersion[GXA_PACKS];
	size_t held = 0;
	int loaded = 0;
	struct VDirEntry* entry;
	dir->rewind(dir);
	while ((entry = dir->listNext(dir))) {
		const char* name = entry->name(entry);
		if (!name || !_isPack(name, strlen(name))) {
			continue;
		}
		struct GXAPack* pack = GXAPackOpen(dir->openFile(dir, name, O_RDONLY));
		if (!pack) {
			continue;
		}
		enum GXAMatch match = _match(target, pack);
		if (match == GXA_MATCH_VERSION && held < GXA_PACKS) {
			byVersion[held++] = pack;
		} else if (match == GXA_MATCH_SHA1 && GXAAddPack(*target->slot, pack)) {
			mLOG(GXA, INFO, "Loaded %s, which is for this ROM", name);
			++loaded;
		} else {
			GXAPackClose(pack);
		}
	}
	size_t i;
	for (i = 0; i < held; ++i) {
		if (GXAAddPack(*target->slot, byVersion[i])) {
			mLOG(GXA, INFO, "Loaded \"%s\", which is for this ROM", GXAPackTitle(byVersion[i]));
			++loaded;
		} else {
			GXAPackClose(byVersion[i]);
		}
	}
	return loaded;
}

int mCoreAutoloadGXA(struct mCore* core) {
	struct GXATarget target;
	if (!_target(core, &target)) {
		return 0;
	}
	GXADestroy(*target.slot);
	*target.slot = NULL;
	if (!target.rom) {
		return 0;
	}
	*target.slot = GXACreate();
	struct VDir* dir = core->dirs.base;
	if (!dir) {
		return 0;
	}

	int loaded = 0;
	bool refused = false;
	struct VFile* vf = mDirectorySetOpenSuffix(&core->dirs, dir, ".gxa", O_RDONLY);
	if (vf) {
		if (_add(&target, vf, core->dirs.baseName)) {
			++loaded;
		} else {
			refused = true;
		}
	}

	size_t stem = strlen(core->dirs.baseName);
	struct VDirEntry* entry;
	dir->rewind(dir);
	while ((entry = dir->listNext(dir))) {
		const char* name = entry->name(entry);
		size_t length = name ? strlen(name) : 0;
		// "<base>." + at least one character + ".gxa"
		if (length < stem + 6 || strncmp(name, core->dirs.baseName, stem) || name[stem] != '.' || !_isPack(name, length)) {
			continue;
		}
		vf = dir->openFile(dir, name, O_RDONLY);
		if (vf && _add(&target, vf, name)) {
			++loaded;
		} else {
			refused = true;
		}
	}
	if (!loaded) {
		loaded = _addOthers(&target, dir);
	}
	return !loaded && refused ? -1 : loaded;
}

#endif
