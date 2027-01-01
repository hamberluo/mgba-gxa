/* Copyright (c) 2013-2026 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "util/test/suite.h"

#include <mgba/core/config.h>
#include <mgba/core/core.h>
#include <mgba/core/serialize.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/gxa.h>
#include <mgba-util/audio-buffer.h>
#include <mgba-util/memory.h>
#include <mgba-util/string.h>
#include <mgba-util/vfs.h>

// The conformance ROM and pack of the gba-gxa repository (test-rom)
#define RESULT 0x02000100
#define RESULT_MAGIC 0x52415847
#define ALL_CASES 0x7FF

#define REG(OFFSET) (0x04FFFA00 + (OFFSET))
#define GAMEVOL REG(0x0A)
#define CH0_TRACK REG(0x10)
#define CH0_CTRL REG(0x12)
#define CH0_VOL REG(0x14)
#define CH0_STATE REG(0x18)
#define PLAY 1
#define STOP 3

static struct mCore* _load(void) {
	char path[PATH_MAX];
	const char* dir = strstr(__FILE__, "gxa.c");
	snprintf(path, sizeof(path), "%.*sgxa/conformance.gba", (int) (dir - __FILE__), __FILE__);
	struct mCore* core = mCoreFind(path);
	assert_non_null(core);
	assert_true(core->init(core));
	mCoreInitConfig(core, NULL);
	core->opts.volume = 0x100;
	assert_true(mCoreLoadFile(core, path));
	return core;
}

static void _unload(struct mCore* core) {
	mCoreConfigDeinit(&core->config);
	core->deinit(core);
}

static int _peak(struct mCore* core, int frames) {
	struct mAudioBuffer* buffer = core->getAudioBuffer(core);
	int peak = 0;
	mAudioBufferClear(buffer);
	while (frames--) {
		core->runFrame(core);
		int16_t s[2];
		while (mAudioBufferRead(buffer, s, 1)) {
			int c;
			for (c = 0; c < 2; ++c) {
				if (abs(s[c]) > peak) {
					peak = abs(s[c]);
				}
			}
		}
	}
	return peak;
}

M_TEST_DEFINE(conformance) {
	struct mCore* core = _load();
	assert_int_equal(mCoreAutoloadGXA(core), 1);
	core->reset(core);
	int i;
	for (i = 0; i < 900 && core->busRead32(core, RESULT + 8) != 1; ++i) {
		core->runFrame(core);
	}
	assert_int_equal(core->busRead32(core, RESULT), RESULT_MAGIC);
	assert_int_equal(core->busRead32(core, RESULT + 8), 1);
	assert_int_equal(core->busRead32(core, RESULT + 4), ALL_CASES);
	_unload(core);
}

M_TEST_DEFINE(audible) {
	struct mCore* core = _load();
	assert_int_equal(mCoreAutoloadGXA(core), 1);
	core->reset(core);
	struct GBA* gba = core->board;
	int i;
	for (i = 0; i < 900 && core->busRead32(core, RESULT + 8) != 1; ++i) {
		core->runFrame(core);
	}
	core->busWrite16(core, GAMEVOL, 0);
	_peak(core, 10);
	assert_int_equal(_peak(core, 5), 0);

	core->busWrite16(core, CH0_VOL, 0x100);
	core->busWrite16(core, CH0_TRACK, 1);
	core->busWrite16(core, CH0_CTRL, PLAY);
	assert_int_equal(core->busRead16(core, CH0_STATE) & 1, 1);
	struct VFile* saved = VFileMemChunk(NULL, 0);
	assert_true(mCoreSaveStateNamed(core, saved, 0));
	int full = _peak(core, 5);
	assert_true(full > 500);

	// The state brings the play back, and the emulator's own volume and mute hold for GXA too
	core->busWrite16(core, CH0_CTRL, STOP);
	assert_int_equal(core->busRead16(core, CH0_STATE) & 1, 0);
	saved->seek(saved, 0, SEEK_SET);
	assert_true(mCoreLoadStateNamed(core, saved, 0));
	assert_int_equal(core->busRead16(core, CH0_STATE) & 1, 1);
	gba->audio.masterVolume = 0x80;
	int half = _peak(core, 5);
	assert_true(half > full * 2 / 5 && half < full * 3 / 5);
	saved->seek(saved, 0, SEEK_SET);
	assert_true(mCoreLoadStateNamed(core, saved, 0));
	gba->audio.masterVolume = 0;
	assert_int_equal(_peak(core, 5), 0);
	saved->close(saved);
	_unload(core);
}

M_TEST_DEFINE(otherRom) {
	struct mCore* core = _load();
	struct GBA* gba = core->board;
	void* rom = anonymousMemoryMap(GBA_SIZE_ROM0);
	memcpy(rom, gba->memory.rom, gba->pristineRomSize);
	memcpy((char*) rom + 0xA0, "ANOTHER GAMEXXXX", 16);
	void* original = gba->memory.rom;
	gba->memory.rom = rom;
	assert_int_equal(mCoreAutoloadGXA(core), -1);
	assert_int_equal(GXAPackCount(gba->gxa), 0);
	gba->memory.rom = original;
	mappedMemoryFree(rom, GBA_SIZE_ROM0);
	_unload(core);
}

// Beside the ROM, all with track 1: packs for its header only, its version and its SHA-1. The names put the best last
// where a directory is listed by name.
M_TEST_DEFINE(otherName) {
	struct mCore* core = _load();
	struct GBA* gba = core->board;
	strlcpy(core->dirs.baseName, "renamed", sizeof(core->dirs.baseName));
	assert_int_equal(mCoreAutoloadGXA(core), 1);
	assert_string_equal(GXAPackTitle(GXAGetPack(gba->gxa)), "by sha1");

	void* rom = anonymousMemoryMap(GBA_SIZE_ROM0);
	memcpy(rom, gba->memory.rom, gba->pristineRomSize);
	((char*) rom)[gba->pristineRomSize - 1] ^= 1;
	void* original = gba->memory.rom;
	gba->memory.rom = rom;
	assert_int_equal(mCoreAutoloadGXA(core), 1);
	assert_string_equal(GXAPackTitle(GXAGetPack(gba->gxa)), "by version");
	memcpy((char*) rom + 0xA0, "ANOTHER GAMEXXXX", 16);
	assert_int_equal(mCoreAutoloadGXA(core), 0);
	memcpy((char*) rom + 0xA0, (char*) original + 0xA0, 16);
	((uint8_t*) rom)[0xBC] = 1;   // a version no rule names
	assert_int_equal(mCoreAutoloadGXA(core), 0);
	gba->memory.rom = original;
	mappedMemoryFree(rom, GBA_SIZE_ROM0);
	_unload(core);
}

M_TEST_SUITE_DEFINE(GXA,
	cmocka_unit_test(conformance),
	cmocka_unit_test(audible),
	cmocka_unit_test(otherRom),
	cmocka_unit_test(otherName))
