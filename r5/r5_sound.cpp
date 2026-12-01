/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * BSoundPlayer audio backend for vkQuake2 on R5.
 */
#include "r5_platform.h"

#include <Locker.h>
#include <MediaDefs.h>
#include <SoundPlayer.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

struct R5SoundState {
	BSoundPlayer*	player;
	uint8_t*		buffer;
	int				bufferBytes;
	int				sampleBytes;
	int				samples;
	volatile int	readPosBytes;
	BLocker			lock;

	R5SoundState()
		: player(NULL),
		  buffer(NULL),
		  bufferBytes(0),
		  sampleBytes(2),
		  samples(0),
		  readPosBytes(0),
		  lock("vkq2_sound")
	{
	}
};

static R5SoundState gSound;

static void
sound_play_callback(void* cookie, void* outBuf, size_t size,
	const media_raw_audio_format& format)
{
	(void)format;
	R5SoundState* st = static_cast<R5SoundState*>(cookie);
	if (st == NULL || st->buffer == NULL || st->bufferBytes <= 0) {
		memset(outBuf, 0, size);
		return;
	}

	st->lock.Lock();
	uint8_t* dst = (uint8_t*)outBuf;
	size_t remaining = size;
	int pos = st->readPosBytes;
	while (remaining > 0) {
		int chunk = st->bufferBytes - pos;
		if ((size_t)chunk > remaining)
			chunk = (int)remaining;
		memcpy(dst, st->buffer + pos, (size_t)chunk);
		dst += chunk;
		remaining -= (size_t)chunk;
		pos = (pos + chunk) % st->bufferBytes;
	}
	st->readPosBytes = pos;
	st->lock.Unlock();
}

extern "C" {

int
r5_snd_init(int speed, int channels, int samplebits, int samples,
	uint8_t** out_buffer)
{
	r5_snd_shutdown();

	if (samplebits != 16 || channels < 1 || channels > 2 || samples <= 0)
		return 0;

	gSound.sampleBytes = samplebits / 8;
	gSound.samples = samples;
	gSound.bufferBytes = samples * gSound.sampleBytes;
	gSound.buffer = (uint8_t*)calloc(1, (size_t)gSound.bufferBytes);
	if (gSound.buffer == NULL)
		return 0;
	gSound.readPosBytes = 0;

	media_raw_audio_format fmt = media_raw_audio_format::wildcard;
	fmt.frame_rate = (float)speed;
	fmt.channel_count = (uint32)channels;
	fmt.format = media_raw_audio_format::B_AUDIO_SHORT;
	fmt.byte_order = B_MEDIA_HOST_ENDIAN;
	fmt.buffer_size = 2048 * channels * gSound.sampleBytes;

	gSound.player = new BSoundPlayer(&fmt, "vkQuake2", sound_play_callback,
		NULL, &gSound);
	status_t status = gSound.player->InitCheck();
	if (status != B_OK) {
		syslog(LOG_WARNING, "vkQuake2: sound off: %s", strerror(status));
		delete gSound.player;
		gSound.player = NULL;
		free(gSound.buffer);
		gSound.buffer = NULL;
		return 0;
	}

	gSound.player->SetHasData(true);
	status = gSound.player->Start();
	syslog(status == B_OK ? LOG_INFO : LOG_WARNING,
		"vkQuake2: sound %d Hz %d ch: %s", speed, channels, strerror(status));
	*out_buffer = gSound.buffer;
	return 1;
}

int
r5_snd_get_pos(void)
{
	if (gSound.buffer == NULL || gSound.sampleBytes <= 0)
		return 0;
	return gSound.readPosBytes / gSound.sampleBytes;
}

void
r5_snd_lock(void)
{
	gSound.lock.Lock();
}

void
r5_snd_unlock(void)
{
	gSound.lock.Unlock();
}

void
r5_snd_shutdown(void)
{
	if (gSound.player != NULL) {
		gSound.player->Stop();
		delete gSound.player;
		gSound.player = NULL;
	}
	if (gSound.buffer != NULL) {
		free(gSound.buffer);
		gSound.buffer = NULL;
	}
	gSound.bufferBytes = 0;
	gSound.readPosBytes = 0;
}

} /* extern "C" */
