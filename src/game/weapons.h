#pragma once
// The weapons page of the F10 panel: any of the game's player weapons in any level (weapons.cpp)
#include <cstdint>
#include <string>
#include <vector>

namespace weapons {

struct Choice {
    std::string label;  // display name and the game's code, "AK-47 (AK1)"
    int type;           // index in the level's weapon table
    bool held;          // in one of the player's two slots now
};

struct View {
    bool in_level = false;  // a level is being played: the choices can be given
    std::vector<Choice> choices;
    std::string status;  // the last thing done, or why it could not be
};

View Current();      // any thread
void Give(int type);  // any thread: done on the game thread's next tick
void FillAmmo();      // any thread: both slots' ammunition to full
void FillMedkits();    // any thread: the medkits to the game's maximum
void AddSuppressor();  // any thread: the weapon in hand's suppressor on or off with the game's animation
void SuppressorButton(bool down);  // input thread: the game's suppressor button (the pad's Y) as the game reads it
bool IsExplosiveWeapon(uint32_t weapon, bool& is_m203);  // game thread: RPG, grenade launcher, or M203 (alt barrel)
bool IsM203Weapon(uint32_t weapon);       // game thread: M16A2 + M203 or any weapon with an under-barrel alt magazine
bool IsPistolWeapon(uint32_t weapon);     // game thread: level 1 pistol (PST / PS5)
bool IsGlockWeapon(uint32_t weapon);      // game thread: Glock pistol (GK1 / GK5)
float WeaponClassDamage(uint32_t weapon, bool is_alt_fire);  // game thread: per-hit damage for structural fuel/building HP

}  // namespace weapons
