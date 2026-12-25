#pragma once
struct Want { float x, y; bool fire, pedal, automatic; };
struct Probe {
    int phase, screen, stop, wave, calibrating;
    float clock;
    int continues, enemies;
    struct { bool joined, down; float x, y; int lives, score, shots, hits, heads, assists, weapon, ammo; } p[2];
};
void bot(int player, bool reckless, Want &w);
Probe probe();
