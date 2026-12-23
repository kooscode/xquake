// xui_options.cpp -- the settings (controls, game, picture, sound) and the player (name, model, handicap).
//
// Copyright (C) 1999-2005 Id Software, Inc.; this file is part of the Quake III Arena source code, GPL-2 or later.

#include "xui_screens.hpp"
#include "xui_effects.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace xui {

namespace {

enum Tab { CONTROLS, GAME, PICTURE, SOUND };

const char *const LAYOUTS[] = {"modern", "classic"};

int Round(float value)
{
	return static_cast<int>(std::lround(value));
}

bool InGame()
{
	return xe_ConnectionState() == XE_CA_ACTIVE;
}

}  // namespace

// --- Options

void OptionsScreen::Enter()
{
	Read();
	Build();
}

void OptionsScreen::Read()
{
	layout = std::strcmp(xe_CvarString("ui_padLayout"), "classic") ? 0 : 1;
	lookSpeed = std::clamp(Round(xe_CvarValue("j_lookSpeed") / 20), 4, 20);
	pitchSpeed = std::clamp(Round(xe_CvarValue("j_lookPitchSpeed") / 20), 3, 16);
	curve = std::clamp(Round(xe_CvarValue("j_lookCurve")) - 1, 0, 2);
	turnBoost = xe_CvarValue("j_turnBoost") > 0;
	invert = xe_CvarValue("m_pitch") < 0;
	aimAssist = std::clamp(xe_CvarInteger("cl_aimAssist"), 0, 3);
	deadZone = std::clamp(Round(xe_CvarValue("joy_threshold") / 0.05f), 1, 8);

	crosshair = std::clamp(xe_CvarInteger("cg_drawCrosshair"), 0, 9);
	fov = std::clamp(Round(xe_CvarValue("cg_fov") / 5), 16, 26);
	showFps = xe_CvarInteger("cg_drawFPS") != 0;
	drawGun = xe_CvarInteger("cg_drawGun") != 0;
	autoSwitch = xe_CvarInteger("cg_autoswitch") != 0;
	marks = xe_CvarInteger("cg_marks") != 0;
	icons3d = xe_CvarInteger("cg_draw3dIcons") != 0;
	blood = xe_CvarInteger("com_blood") != 0;

	bloom = xe_CvarInteger("r_bloom") != 0;
	bloomIntensity = std::clamp(Round(xe_CvarValue("r_bloomIntensity") * 10), 0, 20);
	vignette = std::clamp(Round(xe_CvarValue("r_vignette") * 20), 0, 12);

	effects = std::clamp(Round(xe_CvarValue("s_volume") * 10), 0, 10);
	music = std::clamp(Round(xe_CvarValue("s_musicvolume") * 10), 0, 10);
}

void OptionsScreen::Build()
{
	using ui::Field;
	using ui::FieldKind;
	fields[CONTROLS] = {
		Field{.kind = FieldKind::CHOICE, .label = "BUTTON LAYOUT", .value = &layout, .choices = {"MODERN", "CLASSIC"}},
		Field{.kind = FieldKind::SLIDER, .label = "LOOK SPEED", .value = &lookSpeed, .minimum = 4, .maximum = 20, .shownStep = 20},
		Field{.kind = FieldKind::SLIDER, .label = "UP AND DOWN", .value = &pitchSpeed, .minimum = 3, .maximum = 16, .shownStep = 20},
		Field{.kind = FieldKind::CHOICE, .label = "STICK RESPONSE", .value = &curve, .choices = {"LINEAR", "SMOOTH", "PRECISE"}},
		Field{.kind = FieldKind::SWITCH, .label = "FAST TURN", .on = &turnBoost},
		Field{.kind = FieldKind::SWITCH, .label = "INVERT LOOK", .on = &invert},
		Field{.kind = FieldKind::CHOICE, .label = "AIM ASSIST", .value = &aimAssist, .choices = {"OFF", "LOW", "STANDARD", "STRONG"}},
		Field{.kind = FieldKind::SLIDER, .label = "DEAD ZONE", .value = &deadZone, .minimum = 1, .maximum = 8, .shownStep = 5, .suffix = "%"},
	};
	fields[GAME] = {
		Field{.kind = FieldKind::CHOICE, .label = "CROSSHAIR", .value = &crosshair,
		      .choices = {"NONE", "1", "2", "3", "4", "5", "6", "7", "8", "9"}},
		Field{.kind = FieldKind::SLIDER, .label = "FIELD OF VIEW", .value = &fov, .minimum = 16, .maximum = 26, .shownStep = 5},
		Field{.kind = FieldKind::SWITCH, .label = "SHOW WEAPON", .on = &drawGun},
		Field{.kind = FieldKind::SWITCH, .label = "AUTO SWITCH WEAPON", .on = &autoSwitch},
		Field{.kind = FieldKind::SWITCH, .label = "MARKS ON WALLS", .on = &marks},
		Field{.kind = FieldKind::SWITCH, .label = "3D ICONS", .on = &icons3d},
		Field{.kind = FieldKind::SWITCH, .label = "BLOOD", .on = &blood},
	};
	fields[PICTURE] = {
		Field{.kind = FieldKind::SWITCH, .label = "BLOOM", .on = &bloom},
		Field{.kind = FieldKind::SLIDER, .label = "BLOOM STRENGTH", .value = &bloomIntensity, .minimum = 0, .maximum = 20,
		      .shownStep = 10, .suffix = "%", .usable = bloom},
		Field{.kind = FieldKind::SLIDER, .label = "DARK EDGES", .value = &vignette, .minimum = 0, .maximum = 12, .shownStep = 5, .suffix = "%"},
		Field{.kind = FieldKind::SWITCH, .label = "SHOW FRAME RATE", .on = &showFps},
	};
	// the games' music: each map's own, a random track, or one track of the game data's
	musicTracks.clear();
	std::vector<std::string> trackNames = {"MAP'S OWN", "RANDOM"};
	std::vector<char> list(4096);
	int count = xe_FileList("music", ".ogg", list.data(), static_cast<int>(list.size()));
	const char *name = list.data();
	for (int n = 0; n < count; n++, name += std::strlen(name) + 1) {
		std::string track(name);
		musicTracks.push_back("music/" + track);
		trackNames.push_back(ui::UpperCase(track.substr(0, track.size() - 4)));
	}
	std::string chosen = xe_CvarString("cl_gameMusic");
	gameMusic = chosen == "random" ? 1 : 0;
	for (size_t n = 0; n < musicTracks.size(); n++)
		if (!strcasecmp(musicTracks[n].c_str(), chosen.c_str()))
			gameMusic = static_cast<int>(n) + 2;
	fields[SOUND] = {
		Field{.kind = FieldKind::SLIDER, .label = "EFFECTS", .value = &effects, .minimum = 0, .maximum = 10, .shownStep = 10, .suffix = "%"},
		Field{.kind = FieldKind::SLIDER, .label = "MUSIC", .value = &music, .minimum = 0, .maximum = 10, .shownStep = 10, .suffix = "%"},
		Field{.kind = FieldKind::CHOICE, .label = "GAME MUSIC", .value = &gameMusic, .choices = trackNames},
	};
}

void OptionsScreen::Write(int tabWritten, int field)
{
	char value[32];
	auto set = [&value](const char *name, float number) {
		std::snprintf(value, sizeof(value), "%g", number);
		xe_CvarSet(name, value);
	};
	switch (tabWritten) {
	case CONTROLS:
		switch (field) {
		case 0: {
			char command[64];
			std::snprintf(command, sizeof(command), "padlayout %s\n", LAYOUTS[layout]);
			xe_Command(command);
			xe_CvarSet("ui_padLayout", LAYOUTS[layout]);
			break;
		}
		case 1: set("j_lookSpeed", lookSpeed * 20.0f); break;
		case 2: set("j_lookPitchSpeed", pitchSpeed * 20.0f); break;
		case 3: set("j_lookCurve", curve + 1.0f); break;
		case 4: set("j_turnBoost", turnBoost ? 160.0f : 0.0f); break;
		case 5: set("m_pitch", std::fabs(xe_CvarValue("m_pitch")) * (invert ? -1.0f : 1.0f)); break;
		case 6: set("cl_aimAssist", static_cast<float>(aimAssist)); break;
		case 7: set("joy_threshold", deadZone * 0.05f); break;
		}
		return;
	case GAME:
		switch (field) {
		case 0: set("cg_drawCrosshair", static_cast<float>(crosshair)); break;
		case 1: set("cg_fov", fov * 5.0f); break;
		case 2: set("cg_drawGun", drawGun); break;
		case 3: set("cg_autoswitch", autoSwitch); break;
		case 4: set("cg_marks", marks); break;
		case 5: set("cg_draw3dIcons", icons3d); break;
		case 6: set("com_blood", blood); break;
		}
		return;
	case PICTURE:
		switch (field) {
		case 0:
			set("r_bloom", bloom);
			fields[PICTURE][1].usable = bloom;
			break;
		case 1: set("r_bloomIntensity", bloomIntensity * 0.1f); break;
		case 2: set("r_vignette", vignette * 0.05f); break;
		case 3: set("cg_drawFPS", showFps); break;
		}
		return;
	case SOUND:
		switch (field) {
		case 0: set("s_volume", effects * 0.1f); break;
		case 1: set("s_musicvolume", music * 0.1f); break;
		case 2:
			xe_CvarSet("cl_gameMusic", gameMusic == 0 ? "map" : gameMusic == 1 ? "random"
			                                                     : musicTracks[gameMusic - 2].c_str());
			break;
		}
		return;
	}
}

bool OptionsScreen::Fullscreen() const
{
	// over a game the picture's settings show on the game itself
	return !InGame();
}

void OptionsScreen::Draw()
{
	if (InGame())
		DrawVeil(tab == PICTURE ? 0.25f : 0.6f);
	else
		DrawBackdrop();
	DrawScreenTitle("OPTIONS");
	// the campaign's frame: the tabs as words inside it, the chosen one burning, the settings under them
	ui::Rect area = GetContentArea();
	ui::Rect frame{area.x - 10, area.y - 6, area.w + 20, area.h + 12};
	DrawFrame(frame, 14);
	ui::Panel panel;
	{
		BarePanelsScope bare;
		panel = ui::DrawTabs(ui::Inset(frame, 20), {"CONTROLS", "GAME", "VIDEO", "SOUND"}, tab, tabs);
	}
	{
		ui::ClipScope clip(panel.rect);
		ui::OffsetScope slide(ui::GetTabSlide(tabs), 0);
		ui::DrawForm(ui::Rect{panel.x + 6, panel.y + 6, panel.width - 12, panel.bottom - panel.y - 12}, fields[tab], forms[tab]);
	}
	DrawLegend({ui::Hint{ui::ArrowGlyph(ui::ButtonShape::LEFT_RIGHT), "CHANGE"}, ui::GetTabsHint(), HintB("BACK")});
}

void OptionsScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	if (button == Button::LEFT_TRIGGER || button == Button::RIGHT_TRIGGER) {
		int next = ui::PressTabs(tab, 4, button);
		if (next != tab) {
			tab = next;
			Play(Sound::MOVE);
		}
		return;
	}
	ui::FormPress press = ui::PressForm(fields[tab], forms[tab], button);
	if (press.result == ui::FormResult::CHANGED) {
		Play(Sound::MOVE);
		Write(tab, press.field);
	} else if (press.result != ui::FormResult::NONE) {
		Play(Sound::MOVE);
	}
}

// --- The player

void PlayerScreen::FindModels()
{
	models.clear();
	// every model's skins: models/players/<model>/icon_<skin>
	std::vector<char> dirs(16 * 1024);
	int count = xe_FileList("models/players", "/", dirs.data(), static_cast<int>(dirs.size()));
	const char *dir = dirs.data();
	for (int n = 0; n < count; n++, dir += std::strlen(dir) + 1) {
		if (!*dir || *dir == '.')
			continue;
		// the list names folders with a slash at their end
		std::string name(dir);
		while (!name.empty() && name.back() == '/')
			name.pop_back();
		if (name.empty())
			continue;
		std::string path = "models/players/" + name;
		std::vector<char> files(4096);
		int skins = xe_FileList(path.c_str(), ".skin", files.data(), static_cast<int>(files.size()));
		const char *file = files.data();
		for (int k = 0; k < skins; k++, file += std::strlen(file) + 1) {
			// head_<skin>.skin, lower_<skin>.skin, upper_<skin>.skin: one each
			if (std::strncmp(file, "upper_", 6))
				continue;
			std::string skin(file + 6);
			skin = skin.substr(0, skin.size() - 5);
			models.push_back(skin == "default" ? name : name + "/" + skin);
		}
	}
	std::sort(models.begin(), models.end());
	models.erase(std::unique(models.begin(), models.end()), models.end());
}

void PlayerScreen::Enter()
{
	FindModels();
	std::string current = xe_CvarString("model");
	// a model saved with a doubled slash by an earlier build ("assassin//red")
	for (size_t at; (at = current.find("//")) != std::string::npos;)
		current.erase(at, 1);
	model = 0;
	for (size_t n = 0; n < models.size(); n++)
		if (models[n] == current || models[n] + "/default" == current)
			model = static_cast<int>(n);
	handicap = std::clamp(xe_CvarInteger("handicap") / 5, 1, 20);
	if (handicap == 0)
		handicap = 20;
	name.text = xe_CvarString("name");
	name.caret = name.text.size();
	name.maximumLength = 32;
	typing = false;

	fields = {
		ui::Field{.kind = ui::FieldKind::TEXT, .label = "NAME", .text = &name},
		ui::Field{.kind = ui::FieldKind::CHOICE, .label = "MODEL", .value = &model, .choices = models},
		ui::Field{.kind = ui::FieldKind::SLIDER, .label = "HANDICAP", .value = &handicap, .minimum = 1, .maximum = 20,
		          .shownStep = 5, .suffix = "%"},
	};
}

bool PlayerScreen::Fullscreen() const
{
	return !InGame();
}

void PlayerScreen::Draw()
{
	if (InGame())
		DrawVeil(0.6f);
	else
		DrawBackdrop();
	DrawScreenTitle("PLAYER");
	// the settings at the left, the player as the game shows them at the right
	ui::Rect left, right;
	DrawSplitFrames(GetContentArea(), 0.6f, &left, &right);
	{
		ui::AsWrittenScope asWritten;
		ui::DrawForm(left, fields, form, 34);
	}
	if (model < static_cast<int>(models.size())) {
		std::string chosen = models[model];
		std::string modelName = chosen, skin = "default";
		if (size_t slash = chosen.find('/'); slash != std::string::npos) {
			modelName = chosen.substr(0, slash);
			skin = chosen.substr(slash + 1);
		}
		float size = std::min(right.w, right.h - 60);
		ui::Rect icon{right.x + (right.w - size) / 2, right.y, size, size};
		DrawLevelshotPicture("models/players/" + modelName + "/icon_" + skin + ".dds", icon);
		ui::AsWrittenScope asWritten;
		float y = icon.y + icon.h + 10;
		ui::DrawCentredText(right.x + right.w / 2, y, ui::ShortenToWidth(CleanName(name.text), right.w), ui::MakeColour(0xF4DCC8));
		ui::DrawCentredText(right.x + right.w / 2, y + ui::GetTextHeight() + 4,
		                    ui::UpperCase(modelName + (skin == "default" ? "" : "  " + skin)), ui::GetTheme().dimText);
	}

	if (typing) {
		ui::Rect screen = ui::GetScreenArea();
		DrawVeil(0.6f);
		ui::Rect box{screen.w / 2 - 220, 110, 440, 30};
		ui::DrawText(box.x, box.y - 22, "NAME", ui::MakeColour(0xD8CBB8));
		ui::DrawTextBox(box, name, true);
		ui::DrawKeyboard(ui::PlaceKeyboard(keyboard, screen, 160), keyboard);
		return;
	}
	DrawLegend({HintA("CHANGE"), ui::Hint{ui::ArrowGlyph(ui::ButtonShape::LEFT_RIGHT), "CHANGE"}, HintB("BACK")});
}

void PlayerScreen::Press(Button button, bool repeat)
{
	(void)repeat;
	if (typing) {
		ui::KeyboardResult result = ui::PressKeyboard(keyboard, name, button);
		if (result == ui::KeyboardResult::CANCEL || (button == Button::B && name.text.empty())) {
			name.text = before;
			name.caret = name.text.size();
			typing = false;
			Play(Sound::BACK);
		} else if (result == ui::KeyboardResult::ENTER) {
			if (name.text.empty())
				name.text = before;
			xe_CvarSet("name", name.text.c_str());
			typing = false;
			Play(Sound::SELECT);
		}
		return;
	}
	if (button == Button::B) {
		Play(Sound::BACK);
		Pop();
		return;
	}
	ui::FormPress press = ui::PressForm(fields, form, button);
	switch (press.result) {
	case ui::FormResult::ACTIVATED:
		if (press.field == 0) {
			before = name.text;
			typing = true;
			ui::OpenKeyboard(keyboard, ui::KeyboardLayout::TEXT);
			Play(Sound::SELECT);
		}
		return;
	case ui::FormResult::CHANGED:
		Play(Sound::MOVE);
		if (press.field == 1 && model < static_cast<int>(models.size())) {
			xe_CvarSet("model", models[model].c_str());
			xe_CvarSet("headmodel", models[model].c_str());
		} else if (press.field == 2) {
			xe_CvarSetValue("handicap", handicap * 5.0f);
		}
		return;
	case ui::FormResult::NONE:
		return;
	default:
		Play(Sound::MOVE);
		return;
	}
}

}  // namespace xui
