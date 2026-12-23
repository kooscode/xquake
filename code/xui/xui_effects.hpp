// xui_effects.hpp -- the menus' fire, smoke and iron (xui_effects.cpp).
//
// Copyright (C) 1999-2005 Id Software, Inc.; this file is part of the Quake III Arena source code, GPL-2 or later.

#pragma once

#include "xui_local.hpp"

namespace xui {

// Their textures: made or loaded on first use, freed with the menus' other pictures
void LoadEffects();
void FreeEffects();
// Whether the menus' textures are all in (they load again after a video restart)
bool EffectsReady();
// The repeating lava the fire is made of (also the lists' selection bars')
const canvas::Texture *GetFireTexture();

// The backdrop's air, strength 0 to 1: banks of smoke rising at the sides, a curtain of fire along the bottom, embers
// and ash rising
// (front: a thinner layer drawn over the screen's panels)
void DrawSmokeBanks(float strength, bool front = false);
void DrawFireCurtain(float strength);
void DrawEmbersAndAsh(float strength, bool front = false);

// The intro, once when the menus first come up: "MADE WITH XODK" forged from sparks, bursting in a flash, its embers
// and ash sinking over the main menu. Drawn over the main menu's own frame.
void StartIntro();
bool IntroPlaying();
void SkipIntro();
bool IntroFillsScreen();  // up to the end of its burst's flash: nothing of the menu's is to be drawn over it
void DrawIntro();

// A riveted iron frame with cut corners round r, border thick, its inside recessed
void DrawFrame(const ui::Rect &r, float border = 14);
// A plain dark iron frame with cut corners, no rivets or glow (panels inside screens)
void DrawPlainFrame(const ui::Rect &r, float border);
// A card's ground (a map's): nothing, or lit, a soft dark red glow
void DrawCard(const ui::Rect &r, bool lit);
// A tab's plate, its top corners cut, burning (the selected tab)
void DrawTabPlate(const ui::Rect &r, bool lit);
// A bevelled rusted plate with pointed ends and a rivet at each (a menu button); lit: its edge burning, lava (0 to 1)
// of fire inside it; glow: a soft glow and a dark rim past its edge (menu buttons; none for small plates, as tabs);
// washed: its fire a washed-out orange, not red (a chosen row, whose red controls must stand out on it)
void DrawPlate(const ui::Rect &r, bool lit, float lava = 1, bool glow = true, bool washed = false);

}  // namespace xui
