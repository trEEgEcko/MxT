/* audio_test: drives the fake DirectSound objects like the game does (CreateSoundBuffer, Lock, write samples, Play, SetVolume/Pan/Frequency,
 * DuplicateSoundBuffer, Stop, Release) and checks what the software mixer produces: level, pitch, pan, volume, looping / one-shot end,
 * play cursor, status, duplicates sharing data, and thread safety (game thread hammering Play/Stop while another thread mixes).
 * build: cc -O2 -Isrc -o audio_test tests/audio_test.c src/com.c src/hle.c src/x86.c src/pe_loader.c -lm -lpthread   run: ./audio_test */
#define _GNU_SOURCE
#include "hle.h"
#include "host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <pthread.h>
#include <sys/mman.h>
#define STK 0x2f0000u
static uint32_t rd(uint32_t a) { uint32_t v; memcpy(&v, (void *)(uintptr_t)a, 4); return v; }
static void wr(uint32_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, 4); }
static pthread_mutex_t call_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t call(const char *name, int na, ...) {
    pthread_mutex_lock(&call_mu);
    x86_cpu c; memset(&c, 0, sizeof c); va_list ap; va_start(ap, na);
    uint32_t esp = STK + 0x1f000 - 4 * (uint32_t)na;
    for (int i = 0; i < na; i++) wr(esp + 4 * (uint32_t)i, va_arg(ap, uint32_t));
    va_end(ap);
    esp -= 4; wr(esp, 0x12345678u);
    c.r[ESP] = esp;
    mxt_com_call(&c, name, na);
    uint32_t r = c.r[EAX]; pthread_mutex_unlock(&call_mu); return r;
}
static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static uint32_t DESC = STK + 0x100, WFX = STK + 0x200, OUT = STK + 0x300, SCR = STK + 0x400;
static uint32_t mk(uint32_t ds, uint32_t sr, int ch, int bits, uint32_t frames, double hz, double amp, int flags) {
    memset((void *)(uintptr_t)WFX, 0, 24); wr(WFX, 1u | ((uint32_t)ch << 16)); wr(WFX + 4, sr); wr(WFX + 8, sr * ch * bits / 8); wr(WFX + 12, (uint32_t)(ch * bits / 8) | ((uint32_t)bits << 16));
    memset((void *)(uintptr_t)DESC, 0, 24); wr(DESC, 20); wr(DESC + 4, (uint32_t)flags); wr(DESC + 8, frames * (uint32_t)(ch * bits / 8)); wr(DESC + 16, WFX);
    wr(OUT, 0); if (call("IDirectSound::CreateSoundBuffer", 4, ds, DESC, OUT, 0) != 0) return 0;
    uint32_t b = rd(OUT);
    CHECK(call("IDirectSoundBuffer::Lock", 8, b, 0, frames * (uint32_t)(ch * bits / 8), SCR, SCR + 4, SCR + 8, SCR + 12, 0) == 0, "lock");
    uint8_t *p = (uint8_t *)(uintptr_t)rd(SCR);
    for (uint32_t i = 0; i < frames; i++) for (int k = 0; k < ch; k++) {
        double v = sin(2 * M_PI * hz * i / sr) * amp;
        if (bits == 16) { int16_t s = (int16_t)lrint(v); memcpy(p + (i * ch + k) * 2, &s, 2); } else p[i * ch + k] = (uint8_t)(128 + lrint(v / 256));
    }
    return b;
}
static int16_t o[2 * 44100];
static void stats(int n, int *peakL, int *peakR, int *cross) {
    int pl = 0, pr = 0, cr = 0;
    for (int i = 0; i < n; i++) { int l = o[2 * i], r = o[2 * i + 1]; if (abs(l) > pl) pl = abs(l); if (abs(r) > pr) pr = abs(r); if (i && ((o[2 * i - 2] < 0) != (l < 0))) cr++; }
    *peakL = pl; *peakR = pr; *cross = cr;
}
static void *hammer(void *a) { uint32_t b = (uint32_t)(uintptr_t)a; for (int i = 0; i < 20000; i++) { call("IDirectSoundBuffer::Play", 4, b, 0, 0, 1); call("IDirectSoundBuffer::SetVolume", 2, b, (uint32_t)-(i % 3000)); call("IDirectSoundBuffer::Stop", 1, b); } return 0; }
int main(void) {
    mmap((void *)STK, 0x20000, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    mxt_pe_info in; memset(&in, 0, sizeof in); if (mxt_hle_init(&in)) { printf("heap init failed\n"); return 2; }
    uint32_t ds = mxt_com_new_ds(); CHECK(ds, "no DS");
    int pl, pr, cr;
    /* 1. 22050 Hz mono 16-bit 440 Hz, looping: level and pitch (440 Hz over 0.1 s = ~88 zero crossings) */
    uint32_t b = mk(ds, 22050, 1, 16, 22050, 440, 10000, 0x80 | 0x40 | 0x20);
    call("IDirectSoundBuffer::Play", 4, b, 0, 0, 1);
    mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr);
    CHECK(pl > 9800 && pl < 10200 && pl == pr, "level L %d R %d (want ~10000 both)", pl, pr);
    CHECK(cr >= 84 && cr <= 92, "zero crossings %d (want ~88 for 440 Hz)", cr);
    call("IDirectSoundBuffer::GetStatus", 2, b, SCR); CHECK(rd(SCR) == 5, "status %u (want playing|looping = 5)", rd(SCR));
    call("IDirectSoundBuffer::GetCurrentPosition", 3, b, SCR, SCR + 4);
    CHECK(rd(SCR) == (uint32_t)(2205 * 2), "play cursor %u (want %u: 4410 out frames = 2205 source frames)", rd(SCR), 2205 * 2);
    /* 2. volume -600 (hundredths of dB) = -6 dB = x0.5 */
    call("IDirectSoundBuffer::SetVolume", 2, b, (uint32_t)-600);
    mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr);
    CHECK(pl > 4800 && pl < 5100, "volume -6 dB: peak %d (want ~5010)", pl);
    call("IDirectSoundBuffer::GetVolume", 2, b, SCR); CHECK((int32_t)rd(SCR) == -600, "GetVolume");
    /* 3. pan hard left / hard right */
    call("IDirectSoundBuffer::SetVolume", 2, b, 0);
    call("IDirectSoundBuffer::SetPan", 2, b, (uint32_t)-10000); mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr);
    CHECK(pl > 9800 && pr < 5, "pan -10000: L %d R %d", pl, pr);
    call("IDirectSoundBuffer::SetPan", 2, b, 10000); mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr);
    CHECK(pr > 9800 && pl < 5, "pan +10000: L %d R %d", pl, pr);
    call("IDirectSoundBuffer::SetPan", 2, b, 0);
    /* 4. frequency doubled = one octave up */
    call("IDirectSoundBuffer::SetFrequency", 2, b, 44100); mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr);
    CHECK(cr >= 168 && cr <= 184, "SetFrequency 44100: crossings %d (want ~176)", cr);
    call("IDirectSoundBuffer::SetFrequency", 2, b, 0); call("IDirectSoundBuffer::GetFrequency", 2, b, SCR); CHECK(rd(SCR) == 22050, "frequency back to original: %u", rd(SCR));
    /* 5. Stop: silence, status 0 */
    call("IDirectSoundBuffer::Stop", 1, b); mxt_audio_mix(o, 441); stats(441, &pl, &pr, &cr); CHECK(pl == 0 && pr == 0, "stopped buffer still sounds: %d", pl);
    call("IDirectSoundBuffer::GetStatus", 2, b, SCR); CHECK(rd(SCR) == 0, "status after stop %u", rd(SCR));
    /* 6. one-shot ends by itself: 0.25 s sound, mix 0.5 s */
    uint32_t one = mk(ds, 22050, 1, 16, 5512, 1000, 8000, 0);
    call("IDirectSoundBuffer::Play", 4, one, 0, 0, 0);
    mxt_audio_mix(o, 22050); int tail = 0; for (int i = 11025 + 100; i < 22050; i++) tail |= o[2 * i] | o[2 * i + 1];
    CHECK(tail == 0, "one-shot kept sounding after its end"); stats(11000, &pl, &pr, &cr); CHECK(pl > 7500, "one-shot level %d", pl);
    call("IDirectSoundBuffer::GetStatus", 2, one, SCR); CHECK(rd(SCR) == 0, "one-shot status after end %u", rd(SCR));
    /* 7. two voices sum (looping 440 Hz buffer + duplicate, both ~10000) */
    uint32_t dup = 0; wr(OUT, 0); CHECK(call("IDirectSound::DuplicateSoundBuffer", 3, ds, b, OUT) == 0, "duplicate"); dup = rd(OUT);
    call("IDirectSoundBuffer::Play", 4, b, 0, 0, 1); call("IDirectSoundBuffer::SetCurrentPosition", 2, b, 0);
    call("IDirectSoundBuffer::Play", 4, dup, 0, 0, 1);
    mxt_audio_mix(o, 441); stats(441, &pl, &pr, &cr); CHECK(pl > 19000 && pl <= 20100, "two voices should add up: peak %d", pl);
    /* 8. stereo 8-bit buffer */
    uint32_t st8 = mk(ds, 11025, 2, 8, 11025, 200, 12000, 0);
    call("IDirectSoundBuffer::Play", 4, st8, 0, 0, 1); call("IDirectSoundBuffer::Stop", 1, b); call("IDirectSoundBuffer::Stop", 1, dup);
    mxt_audio_mix(o, 4410); stats(4410, &pl, &pr, &cr); CHECK(pl > 11500 && pl < 12100 && pl == pr, "stereo 8-bit level L %d R %d", pl, pr);
    call("IDirectSoundBuffer::Stop", 1, st8);
    /* 9. Release to refcount 0 stops the sound */
    call("IDirectSoundBuffer::Play", 4, b, 0, 0, 1); call("IDirectSoundBuffer::Release", 1, b);
    mxt_audio_mix(o, 441); stats(441, &pl, &pr, &cr); CHECK(pl == 0, "released buffer still sounds (%d)", pl);
    /* 10. mxt_audio_off silences everything */
    uint32_t b2 = mk(ds, 22050, 1, 16, 22050, 440, 10000, 0); call("IDirectSoundBuffer::Play", 4, b2, 0, 0, 1);
    mxt_audio_off = 1; mxt_audio_mix(o, 441); stats(441, &pl, &pr, &cr); CHECK(pl == 0, "mxt_audio_off ignored"); mxt_audio_off = 0;
    mxt_audio_mix(o, 441); stats(441, &pl, &pr, &cr); CHECK(pl > 0, "sound did not come back");
    /* 11. thread safety: game thread hammers Play/SetVolume/Stop on several buffers while the audio thread mixes */
    uint32_t hb[3]; pthread_t th[3];
    for (int i = 0; i < 3; i++) hb[i] = mk(ds, 22050, 1, 16, 8000, 300 + 100 * i, 9000, 0);
    for (int i = 0; i < 3; i++) pthread_create(&th[i], 0, hammer, (void *)(uintptr_t)hb[i]);
    for (int k = 0; k < 4000; k++) { mxt_audio_mix(o, 512); }
    for (int i = 0; i < 3; i++) pthread_join(th[i], 0);
    printf("audio_test: %s (%d failures)\n", fails ? "FAIL" : "ALL OK", fails);
    return fails ? 1 : 0;
}
