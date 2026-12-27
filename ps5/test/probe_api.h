#pragma once
struct Want { float x, y; bool fire, pedal, automatic; };
struct Probe {
    int phase, screen, stop, wave, calibrating;
    float clock;
    int continues, enemies;
    struct { bool joined, down; float x, y; int lives, score, shots, hits, heads, assists, weapon, ammo; } p[4];
};
void bot(int player, bool reckless, Want &w);
Probe probe();
/** Puts one of the menus on the screen; false when there are no more. */
bool show_menu(int k);
