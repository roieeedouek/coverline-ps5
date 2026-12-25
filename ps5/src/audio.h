// Synthesised sound. Bus 0 is the TV; buses 1 and 2 are the players' controller speakers.
#pragma once
#include "base.h"

constexpr int AUDIO_RATE = 48000;
enum Mood : u8 { MOOD_MENU, MOOD_MOVE, MOOD_FIGHT, MOOD_BOSS };

void audio_init();
/** Fills interleaved stereo (bus 0) or mono (1, 2). Called from audio threads. */
void audio_mix(int bus, int16_t *out, int frames);
void audio_mood(Mood m);
void audio_music(bool on);

void snd_shot(int weapon, int player); // 0 pistol, 1 smg, 2 shotgun
void snd_dry(int player);
void snd_reload(int player);
void snd_ricochet(float pan);
void snd_thud(float pan, bool head);
void snd_enemy_shot(float pan, bool near_miss);
void snd_warn(float pan);
void snd_explosion(float pan);
void snd_hurt(int player);
void snd_pickup();
void snd_tick(bool high);
void snd_go();
