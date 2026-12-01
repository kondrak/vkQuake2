/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * Quake II SNDDMA_* audio glue backed by R5's BSoundPlayer (r5_sound.cpp).
 */
#include "../client/client.h"
#include "../client/snd_loc.h"
#include "r5_platform.h"

static qboolean snd_inited = false;

qboolean
SNDDMA_Init(void)
{
	int speed = 22050;
	int channels = 2;
	int samplebits = 16;
	int samples = 16384;
	uint8_t* buf = NULL;

	if (s_khz && (int)s_khz->value == 44)
		speed = 44100;
	else if (s_khz && (int)s_khz->value == 11)
		speed = 11025;

	if (!r5_snd_init(speed, channels, samplebits, samples, &buf)) {
		Com_Printf("SNDDMA_Init: BSoundPlayer init failed\n");
		return false;
	}

	dma.channels = channels;
	dma.samplebits = samplebits;
	dma.speed = speed;
	dma.samples = samples;
	dma.submission_chunk = 1;
	dma.samplepos = 0;
	dma.buffer = (byte*)buf;

	snd_inited = true;
	Com_Printf("SNDDMA_Init: BSoundPlayer %d Hz, %d-bit, %d ch\n",
		dma.speed, dma.samplebits, dma.channels);
	return true;
}

int
SNDDMA_GetDMAPos(void)
{
	if (!snd_inited)
		return 0;
	dma.samplepos = r5_snd_get_pos();
	return dma.samplepos;
}

void
SNDDMA_BeginPainting(void)
{
	if (snd_inited)
		r5_snd_lock();
}

void
SNDDMA_Submit(void)
{
	if (snd_inited)
		r5_snd_unlock();
}

void
SNDDMA_Shutdown(void)
{
	if (snd_inited) {
		r5_snd_shutdown();
		dma.buffer = NULL;
		snd_inited = false;
	}
}

/* Music stubs (the Quake II demo has no music tracks; SFX play via BSoundPlayer). */
void Miniaudio_Init(void) {}
void Miniaudio_Play(int track, qboolean looping) { (void)track; (void)looping; }
void Miniaudio_Stop(void) {}
void Miniaudio_Update(void) {}
void Miniaudio_Shutdown(void) {}
