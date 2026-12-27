// 7.1 sound: recorded effects placed in the world, reverb around the listener, and a synthesised score.
// Each player's own gun also plays from their controller.
#pragma once
#include "base.h"

constexpr int AUDIO_RATE = 48000, AUDIO_CH = 8;
enum Channel : u8 { CH_L, CH_R, CH_C, CH_LFE, CH_BL, CH_BR, CH_SL, CH_SR };
enum Mood : u8 { MOOD_MENU, MOOD_MOVE, MOOD_FIGHT, MOOD_BOSS };

void audio_init();
/** Interleaved float; 8 channels in Channel order, or a stereo fold-down. Called from the audio thread. */
void audio_mix(float *out, int frames, int channels);
/** One controller's speaker, 16-bit mono. */
void audio_speaker(int player, int16_t *out, int frames);
/** Where the player's head is; columns right, up, back. `indoors` 0..1 picks the echo. */
void audio_listener(const xf &ear, float indoors);
void audio_mood(Mood m);
void audio_music(bool on);
/** Some receivers take the rear pairs in the other order. */
void audio_swap_rears(bool on);
/** Helicopter; gain 0 stops it. */
void audio_rotor(v3 p, float gain, float pitch);

void snd_shot(int weapon, int player, float side); // 0 pistol, 1 rifle, 2 shotgun; side -1..1 across the screen
void snd_dry(int player);
void snd_reload(int player, int weapon);
void snd_switch(int player);
void snd_casing(v3 p);
void snd_ricochet(v3 p);
void snd_thud(v3 p, bool head);
void snd_fall(v3 p);
void snd_enemy_shot(v3 p, int kind, bool near_miss); // kind 0 rifle, 1 heavy
void snd_warn(v3 p);
void snd_explosion(v3 p, float size);
void snd_step(v3 p, float gain);
void snd_hurt(int player);
void snd_pickup();
void snd_tick(bool high);
void snd_go();
/** Plays a shot from one speaker, for the settings screen. */
void snd_speaker(int channel);
