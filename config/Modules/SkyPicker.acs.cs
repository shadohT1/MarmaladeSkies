// SkyPicker: in-game menu for MarmaladeSkies. Needs a config with Core\Hud.cs (LastHope).
//
//   alt k         open or close (closing saves your settings); a key set in Options > binds replaces it
//   up, down      choose a line
//   left, right   change it; the sky behind the menu changes as you go
//
// With t1-script-libs in config\libs (https://github.com/tr1bes/t1-script-libs, std.hud) the menu is a
// window with tabs, and the mouse works too: click a tab, the arrows, a box or drag a slider.
// Without it, it is a plain list worked by the keys above.
//
// The arrow keys only belong to the picker while it is open. The keys to open the picker,
// switch custom skies on or off and step through skies can also be set in Options, under the binds.

$SkyPicker::KeyMod = "alt";
$SkyPicker::Key = "k";

$SkyPicker::W = 392;
$SkyPicker::H = 138;

$SkyPicker::Tabs = 0;
function SkyPicker::Tab(%label) {
	$SkyPicker::TabLabel[$SkyPicker::Tabs] = %label;
	$SkyPicker::Tabs++;
}
SkyPicker::Tab("Sky");
SkyPicker::Tab("Music");
SkyPicker::Tab("Screen");

// tab, label, MarmaladeSkies::Get key, step, lowest, highest, kind (sky, toggle or slider)
$SkyPicker::Rows = 0;
function SkyPicker::Row(%tab, %label, %key, %step, %min, %max, %kind) {
	%i = $SkyPicker::Rows;
	$SkyPicker::RowTab[%i] = %tab;
	$SkyPicker::Label[%i] = %label;
	$SkyPicker::Get[%i] = %key;
	$SkyPicker::Step[%i] = %step;
	$SkyPicker::Min[%i] = %min;
	$SkyPicker::Max[%i] = %max;
	$SkyPicker::Kind[%i] = %kind;
	$SkyPicker::Rows++;
}
SkyPicker::Row(0, "Sky", "current", 1, 0, 0, "sky");
SkyPicker::Row(0, "Custom skies", "enabled", 1, 0, 1, "toggle");
SkyPicker::Row(0, "Follow the map", "followmap", 1, 0, 1, "toggle");
SkyPicker::Row(0, "Change every", "autocycle", 30, 0, 600, "slider");
SkyPicker::Row(1, "Music reaction", "gain", 0.25, 0, 4, "slider");
SkyPicker::Row(1, "Speed", "speed", 0.25, 0, 3, "slider");
SkyPicker::Row(2, "Horizon fog", "horizonblend", 0.05, 0, 1, "slider");
SkyPicker::Row(2, "Resolution", "skyquality", 25, 25, 100, "slider");

// key, the unit a typed value is in (100: percent, so 100 means 1), and the line's explanation
function SkyPicker::About(%key, %unit, %help) {
	for (%i = 0; %i < $SkyPicker::Rows; %i++)
		if ($SkyPicker::Get[%i] == %key) {
			$SkyPicker::Unit[%i] = %unit;
			$SkyPicker::Help[%i] = %help;
		}
}
SkyPicker::About("current", 1, "Picks a sky by its number; < and > step through them.");
SkyPicker::About("enabled", 1, "Switches the custom skies on or off; off is the map's own sky.");
SkyPicker::About("followmap", 1, "Each map picks the HD version of its own sky, or keeps its sky if none.");
SkyPicker::About("autocycle", 1, "Moves to the next sky every so many seconds; 0 never.");
SkyPicker::About("gain", 100, "How strongly the skies react to sound playing on this PC; 0 ignores it.");
SkyPicker::About("speed", 100, "How fast the skies move; 0 holds them still.");
SkyPicker::About("horizonblend", 100, "Blends the sky into the map's fog at the horizon.");
SkyPicker::About("skyquality", 1, "Sky resolution, percent of the screen's; lower is faster.");

function SkyPicker::Text(%i) {
	%key = $SkyPicker::Get[%i];
	%v = MarmaladeSkies::Get(%key);
	if (%key == "current") {
		if (%v == 0)
			return "turn custom skies on first";
		if (MarmaladeSkies::Get("mapstock") == 1) {
			%sky = MarmaladeSkies::Get("mapsky");
			if (%sky == "")
				return "the map's own";
			return "the map's own (" @ %sky @ ")";
		}
		return MarmaladeSkies::Get("name") @ "  (" @ %v @ " of " @ MarmaladeSkies::Get("count") @ ")";
	}
	if ($SkyPicker::Kind[%i] == "toggle") {
		if (%v == 1)
			return "on";
		return "off";
	}
	if (%key == "autocycle") {
		if (%v == 0)
			return "never";
		return %v @ " seconds";
	}
	if (%key == "skyquality")
		return %v @ " percent";
	return floor(%v * 100 + 0.5) @ " percent";
}

function SkyPicker::Draw() {
	if ($SkyPicker::Window) {
		SkyPicker::DrawWindow();
		return;
	}
	%labels = "";
	%values = "";
	for (%i = 0; %i < $SkyPicker::Rows; %i++) {
		%font = "<f1>";
		if (%i == $SkyPicker::Line)
			%font = "<f2>";
		%labels = %labels @ %font @ $SkyPicker::Label[%i] @ "\n";
		%values = %values @ %font @ SkyPicker::Text(%i) @ "\n";
	}
	Control::setValue("SkyPicker::Labels", %labels);
	Control::setValue("SkyPicker::Values", %values);
}

function SkyPicker::Move(%by) {
	$SkyPicker::Line += %by;
	if ($SkyPicker::Line < 0)
		$SkyPicker::Line = $SkyPicker::Rows - 1;
	if ($SkyPicker::Line >= $SkyPicker::Rows)
		$SkyPicker::Line = 0;
	if ($SkyPicker::Window)
		SkyPicker::ShowTab($SkyPicker::RowTab[$SkyPicker::Line]); // moving past a tab's last line opens the next
	$SkyPicker::Fresh = false;
	SkyPicker::Draw();
}

function SkyPicker::Change(%by) {
	$SkyPicker::Fresh = false;
	%i = $SkyPicker::Line;
	if (%i == 0) {
		SkyPicker::Step(%by);
		return;
	}
	SkyPicker::Set(%i, MarmaladeSkies::Get($SkyPicker::Get[%i]) + %by * $SkyPicker::Step[%i]);
	if ($SkyPicker::Window)
		SkyPicker::PlaceSlider(%i);
}

// Puts line %i at %v, kept within its range, and tells the plugin.
function SkyPicker::Set(%i, %v) {
	if (%v < $SkyPicker::Min[%i])
		%v = $SkyPicker::Min[%i];
	if (%v > $SkyPicker::Max[%i])
		%v = $SkyPicker::Max[%i];
	%key = $SkyPicker::Get[%i];
	if (%key == "enabled") {
		if (%v == 1)
			MarmaladeSkies::Enable();
		else
			MarmaladeSkies::Disable();
	}
	if (%key == "followmap")
		MarmaladeSkies::FollowMap(%v);
	if (%key == "autocycle")
		MarmaladeSkies::AutoCycle(%v);
	if (%key == "gain")
		MarmaladeSkies::SetGain(%v);
	if (%key == "speed")
		MarmaladeSkies::SetSpeed(%v);
	if (%key == "horizonblend")
		MarmaladeSkies::SetHorizonBlend(%v);
	if (%key == "skyquality")
		MarmaladeSkies::SetSkyQuality(%v);
	SkyPicker::Draw();
}

// ---- the window (t1-script-libs) ----

$SkyPicker::WinW = 580;
$SkyPicker::WinH = 244; // the Sky tab's four lines, then the hint
// the flat style's colours (the terrain menu uses the same)
$SkyPicker::Header = "0.118 0.141 0.118";
$SkyPicker::Edge = "0.227 0.259 0.22";
$SkyPicker::Body = "0.063 0.075 0.063";
$SkyPicker::Stripe = "0.086 0.102 0.086";
$SkyPicker::Selected = "0.204 0.141 0.078";
$SkyPicker::Foot = "0.102 0.118 0.102";
$SkyPicker::TabOn = "0.588 0.29 0.055";
$SkyPicker::TabOff = "0.125 0.149 0.125";
$SkyPicker::Button = "0.157 0.18 0.157";
$SkyPicker::BoxEdge = "0.376 0.408 0.369";
$SkyPicker::Accent = "0.941 0.502 0.125";

// One row of controls per line, made once; a tab shows its own lines.
function SkyPicker::MakeWindow() {
	if ($SkyPicker::Made)
		return;
	$SkyPicker::Made = true;
	%p = Obj::named("SkyPickerWin", "HudPanel", 0, 0, $SkyPicker::WinW, $SkyPicker::WinH, 2);
	$SkyPicker::Panel = %p;
	HudPanel::setTitle(%p, "MarmaladeSkies");
	HudPanel::onClose(%p, "SkyPicker::Close", "");
	// the - box: minimizing shows every control again, so the tab is put back after
	%c = Control::getId("SkyPickerWinTabBtn");
	%c.consoleCommand = "SkyPicker::Minimize();";
	// Hud.cs calls a HUD's sleep function when the play screen closes: close the menu with it
	for (%h = 0; %h < $Hud::Count; %h++)
		if ($Hud::Huds[%h, name] == "SkyPickerWin")
			$Hud::Huds[%h, sleep] = "SkyPicker::Close";
	%w = $SkyPicker::WinW;
	%h = $SkyPicker::WinH;
	// The flat style (the same as the terrain menu's): the panel's own frame pieces are refilled, not replaced.
	// The outline becomes the whole window in the header colour; the title box and the - and x boxes lose their
	// borders and take the header colour; a body fill (made next) leaves the header row showing.
	Control::setPosition("SkyPickerWinOutline", 0, 0);
	%o = Control::getId("SkyPickerWinOutline");
	%o.extent = %w @ " " @ %h;
	%o.opaque = "True";
	%o.fillColor = $SkyPicker::Header;
	%o.borderColor = $SkyPicker::Edge;
	%names = "SkyPickerWinTab SkyPickerWinCloseBox SkyPickerWinMinBox";
	for (%k = 0; getWord(%names, %k) != -1; %k++) {
		%c = Control::getId(getWord(%names, %k));
		%c.border = "False";
		%c.fillColor = $SkyPicker::Header;
	}
	// Decoration goes first: a control made later lies over it and takes its clicks, wherever they overlap.
	SkyPicker::Fill("SkyPickerAccent", 1, 23, %w - 2, 1, $SkyPicker::Accent);
	SkyPicker::Fill("SkyPickerBody", 1, 24, %w - 2, %h - 25, $SkyPicker::Body);
	SkyPicker::Fill("SkyPickerFoot", 1, %h - 38, %w - 2, 37, $SkyPicker::Foot);
	// tabs: flat boxes (DrawWindow colours them), then the click layers
	for (%t = 0; %t < $SkyPicker::Tabs; %t++)
		SkyPicker::Fill("SkyPickerTabBox" @ %t, 20 + %t * 112, 32, 104, 24, $SkyPicker::TabOff);
	for (%t = 0; %t < $SkyPicker::Tabs; %t++)
		HudButton::onClick(Obj::named("SkyPickerTab" @ %t, "HudButton", %p, 20 + %t * 112, 32, 104, 24), "SkyPicker::ShowTab", %t);
	// a light stripe behind every other line of a tab, then the selected line's bar and its accent edge
	for (%i = 0; %i < $SkyPicker::Rows; %i++)
		if (SkyPicker::RowInTab(%i) % 2 == 0)
			SkyPicker::Fill("SkyPickerZ" @ %i, 12, 71 + SkyPicker::RowInTab(%i) * 32, %w - 24, 26, $SkyPicker::Stripe);
	SkyPicker::Fill("SkyPickerBar", 12, 71, %w - 24, 26, $SkyPicker::Selected);
	SkyPicker::Fill("SkyPickerBarEdge", 12, 71, 3, 26, $SkyPicker::Accent);
	for (%i = 0; %i < $SkyPicker::Rows; %i++) {
		%y = 76 + SkyPicker::RowInTab(%i) * 32;
		Obj::named("SkyPickerL" @ %i, "HudLabel", %p, 24, %y, 160, 18);
		%kind = $SkyPicker::Kind[%i];
		if (%kind == "sky") {
			// flat squares under the < and > buttons
			SkyPicker::Fill("SkyPickerPA" @ %i, 192, %y - 2, 20, 19, $SkyPicker::Button);
			SkyPicker::Fill("SkyPickerNA" @ %i, %w - 46, %y - 2, 20, 19, $SkyPicker::Button);
			// Before the buttons: setting a label's text widens it to the window, and a label made later lies
			// over the > button and takes its clicks.
			Obj::named("SkyPickerV" @ %i, "HudLabel", %p, 222, %y, %w - 276, 18);
			HudButton::onClick(Obj::named("SkyPickerPrev" @ %i, "HudButton", %p, 190, %y - 3, 24, 22), "SkyPicker::Step", -1);
			HudButton::onClick(Obj::named("SkyPickerNext" @ %i, "HudButton", %p, %w - 48, %y - 3, 24, 22), "SkyPicker::Step", 1);
			// the arrow text is moved to the square's middle: a space before an escaped < shows it twice
			Control::setPosition("SkyPickerPrev" @ %i @ "T", 199, %y - 1);
			Control::setPosition("SkyPickerNext" @ %i @ "T", %w - 39, %y - 1);
		}
		else if (%kind == "toggle") {
			// the check box: a square, and an accent square in it when on (DrawRow shows it)
			%c = SkyPicker::Fill("SkyPickerCB" @ %i, 192, %y + 1, 13, 13, $SkyPicker::Button);
			%c.border = "True";
			%c.borderColor = $SkyPicker::BoxEdge;
			SkyPicker::Fill("SkyPickerCI" @ %i, 195, %y + 4, 7, 7, $SkyPicker::Accent);
			%b = Obj::named("SkyPickerBox" @ %i, "HudButton", %p, 190, %y - 3, %w - 214, 22);
			HudButton::onClick(%b, "SkyPicker::Flip", %i);
		}
		else {
			// the stock slider art draws its + end on black and its - end clear: a black track under it matches them
			%back = newObject("SkyPickerSB" @ %i, FearGui::FGControl, 190, %y, 250, 17);
			HudKit::addChild("SkyPickerWin", "SkyPickerSB" @ %i);
			%back.opaque = "True";
			%back.fillColor = "0 0 0";
			// Inactive sliders draw no knob, and nothing can lie on the track (a control made later takes the
			// clicks on the part it covers), so an accent line under the track shows the value (PlaceMark).
			SkyPicker::Fill("SkyPickerM" @ %i, 206, %y + 18, 2, 3, $SkyPicker::Accent);
			%s = newObject("SkyPickerS" @ %i, FearGui::FGSlider, 190, %y, 250, 17);
			HudKit::addChild("SkyPickerWin", "SkyPickerS" @ %i);
			%s.minVal = "0";
			%s.maxVal = "1";
			%s.numDiscreteValues = "0";
			%s.consoleCommand = "SkyPicker::Slide(" @ %i @ ");";
			// Inactive: the game lets the arrow keys move keyboard focus between the active controls on screen,
			// like Tab, and a control with the focus takes every key, so no key map, the menu's included, sees one.
			// An inactive slider still clicks and drags.
			%s.active = "False";
			FGSlider::setDiscretePositions("SkyPickerS" @ %i, 0);
			Obj::named("SkyPickerV" @ %i, "HudLabel", %p, 456, %y, %w - 476, 18);
		}
	}
	// One line at the bottom: the keys when the window opens or a tab is clicked, then what the selected
	// line does, and a number while one is typed. Typed digits come through the menu's key map, not a text
	// box: a focused text box keeps every key, the game's too, and only Esc gives them back.
	Obj::named("SkyPickerHint", "HudLabel", %p, 24, $SkyPicker::WinH - 32, %w - 48, 18);
	SkyPicker::ShowTab(0);
}

// A flat filled box in the window, under everything made after it.
function SkyPicker::Fill(%name, %x, %y, %w, %h, %color) {
	%c = newObject(%name, FearGui::FGControl, %x, %y, %w, %h);
	HudKit::addChild("SkyPickerWin", %name);
	%c.opaque = "True";
	%c.border = "False";
	%c.fillColor = %color;
	return %c;
}

// Spaces about %px pixels wide, to place text in a label.
function SkyPicker::Space(%px) {
	%sp = Text::width("a a") - Text::width("aa");
	if (%sp < 1)
		%sp = 6;
	%s = "";
	for (%n = floor(%px / %sp + 0.5); %n > 0; %n--)
		%s = %s @ " ";
	return %s;
}

// Which line of its tab line %i is.
function SkyPicker::RowInTab(%i) {
	%n = 0;
	for (%j = 0; %j < %i; %j++)
		if ($SkyPicker::RowTab[%j] == $SkyPicker::RowTab[%i])
			%n++;
	return %n;
}

// The controls of line %i, for showing and hiding.
function SkyPicker::RowControls(%i) {
	%kind = $SkyPicker::Kind[%i];
	%z = "";
	if (SkyPicker::RowInTab(%i) % 2 == 0)
		%z = " SkyPickerZ" @ %i;
	if (%kind == "sky")
		return "SkyPickerL" @ %i @ %z @ " SkyPickerPA" @ %i @ " SkyPickerNA" @ %i @ " SkyPickerV" @ %i @ " SkyPickerPrev" @ %i @ " SkyPickerPrev" @ %i @ "T SkyPickerNext" @ %i @ " SkyPickerNext" @ %i @ "T";
	if (%kind == "toggle")
		return "SkyPickerL" @ %i @ %z @ " SkyPickerCB" @ %i @ " SkyPickerCI" @ %i @ " SkyPickerBox" @ %i @ " SkyPickerBox" @ %i @ "T";
	return "SkyPickerL" @ %i @ %z @ " SkyPickerSB" @ %i @ " SkyPickerS" @ %i @ " SkyPickerM" @ %i @ " SkyPickerV" @ %i;
}

function SkyPicker::ShowTab(%t) {
	if (%t != $SkyPicker::CurTab)
		$SkyPicker::Fresh = true;
	$SkyPicker::CurTab = %t;
	%first = -1;
	for (%i = 0; %i < $SkyPicker::Rows; %i++) {
		%on = $SkyPicker::RowTab[%i] == %t;
		if (%on && %first == -1)
			%first = %i;
		%names = SkyPicker::RowControls(%i);
		for (%k = 0; getWord(%names, %k) != -1; %k++)
			Control::setVisible(getWord(%names, %k), %on);
		if ($SkyPicker::Kind[%i] == "slider")
			SkyPicker::PlaceSlider(%i);
	}
	if ($SkyPicker::RowTab[$SkyPicker::Line] != %t)
		$SkyPicker::Line = %first;
	SkyPicker::Draw();
}

function SkyPicker::Minimize() {
	HudPanel::toggle($SkyPicker::Panel);
	if (Obj::get($SkyPicker::Panel, "collapsed") != 1)
		SkyPicker::ShowTab($SkyPicker::CurTab);
}

function SkyPicker::DrawWindow() {
	for (%t = 0; %t < $SkyPicker::Tabs; %t++) {
		%font = "<f1>";
		if (%t == $SkyPicker::CurTab)
			%font = "<f2>";
		%box = Control::getId("SkyPickerTabBox" @ %t);
		%box.fillColor = $SkyPicker::TabOff;
		if (%t == $SkyPicker::CurTab)
			%box.fillColor = $SkyPicker::TabOn;
		// centred by spaces: a label's own centring uses the width it grows to, not the tab's
		%label = $SkyPicker::TabLabel[%t];
		Control::setValue("SkyPickerTab" @ %t @ "T", %font @ SkyPicker::Space((100 - Text::width(%label)) / 2) @ %label);
	}
	// the bar behind the selected line
	%on = $SkyPicker::Line != -1;
	Control::setVisible("SkyPickerBar", %on);
	Control::setVisible("SkyPickerBarEdge", %on);
	if (%on) {
		%y = 71 + SkyPicker::RowInTab($SkyPicker::Line) * 32;
		Control::setPosition("SkyPickerBar", 12, %y);
		Control::setPosition("SkyPickerBarEdge", 12, %y);
	}
	for (%i = 0; %i < $SkyPicker::Rows; %i++) {
		if ($SkyPicker::RowTab[%i] == $SkyPicker::CurTab)
			SkyPicker::DrawRow(%i);
	}
	SkyPicker::DrawHint();
}

// Typed numbers (the menu's key map): Enter sends one, in the units the selected line shows, to that line.
function SkyPicker::Key(%c) {
	$SkyPicker::Fresh = false;
	if (String::len($SkyPicker::Entry) < 8)
		$SkyPicker::Entry = $SkyPicker::Entry @ %c;
	SkyPicker::DrawHint();
}
function SkyPicker::Back() {
	%n = String::len($SkyPicker::Entry);
	if (%n > 0)
		$SkyPicker::Entry = String::getSubStr($SkyPicker::Entry, 0, %n - 1);
	SkyPicker::DrawHint();
}
function SkyPicker::DrawHint() {
	if (!$SkyPicker::Window)
		return;
	%text = "<f1>" @ $SkyPicker::Help[$SkyPicker::Line];
	if ($SkyPicker::Fresh)
		%text = "<f0>arrows or mouse    type a number, Enter    " @ SkyPicker::CloseKey() @ " closes";
	if (String::len($SkyPicker::Entry) > 0)
		%text = "<f2>" @ $SkyPicker::Entry @ "_     <f0>Enter sets it";
	Control::setValue("SkyPickerHint", %text);
}
function SkyPicker::Enter() {
	%text = $SkyPicker::Entry;
	$SkyPicker::Entry = "";
	SkyPicker::DrawHint();
	if (String::len(%text) == 0 || !$SkyPicker::KeysPushed || $MarmaladeSkies::Loaded != "True")
		return;
	%i = $SkyPicker::Line;
	%v = %text / $SkyPicker::Unit[%i];
	if ($SkyPicker::Kind[%i] == "sky") {
		if (%v >= 1 && %v <= MarmaladeSkies::Get("count"))
			MarmaladeSkies::SetShader(floor(%v));
		SkyPicker::Draw();
		return;
	}
	if ($SkyPicker::Kind[%i] == "toggle") {
		if (%v != 0)
			%v = 1;
	}
	SkyPicker::Set(%i, %v);
	if ($SkyPicker::Kind[%i] == "slider")
		SkyPicker::PlaceSlider(%i);
}

function SkyPicker::DrawRow(%i) {
	%font = "<f1>";
	if (%i == $SkyPicker::Line)
		%font = "<f2>";
	Control::setValue("SkyPickerL" @ %i, %font @ $SkyPicker::Label[%i]);
	if ($SkyPicker::Kind[%i] == "toggle") {
		// the drawn box is left of the text; its accent square shows the value
		Control::setVisible("SkyPickerCI" @ %i, MarmaladeSkies::Get($SkyPicker::Get[%i]) == 1);
		Control::setValue("SkyPickerBox" @ %i @ "T", %font @ SkyPicker::Space(22) @ SkyPicker::Text(%i));
	}
	else {
		Control::setValue("SkyPickerV" @ %i, %font @ SkyPicker::Text(%i));
		if ($SkyPicker::Kind[%i] == "sky") {
			Control::setValue("SkyPickerPrev" @ %i @ "T", %font @ HudText::escape("<"));
			Control::setValue("SkyPickerNext" @ %i @ "T", %font @ HudText::escape(">"));
		}
	}
}

// Sliders are only placed here (opening, a tab, the keys), never by the redraw, so a drag is not fought.
function SkyPicker::PlaceSliders() {
	for (%i = 0; %i < $SkyPicker::Rows; %i++)
		if ($SkyPicker::Kind[%i] == "slider")
			SkyPicker::PlaceSlider(%i);
}

function SkyPicker::PlaceSlider(%i) {
	%v = MarmaladeSkies::Get($SkyPicker::Get[%i]);
	Control::setValue("SkyPickerS" @ %i, (%v - $SkyPicker::Min[%i]) / ($SkyPicker::Max[%i] - $SkyPicker::Min[%i]));
	SkyPicker::PlaceMark(%i);
}
// The value line under slider %i: from the - end to the value, along the track between the slider's ends.
function SkyPicker::PlaceMark(%i) {
	if (!$SkyPicker::Window || $SkyPicker::Kind[%i] != "slider")
		return;
	%f = (MarmaladeSkies::Get($SkyPicker::Get[%i]) - $SkyPicker::Min[%i]) / ($SkyPicker::Max[%i] - $SkyPicker::Min[%i]);
	if (%f < 0)
		%f = 0;
	if (%f > 1)
		%f = 1;
	%m = Control::getId("SkyPickerM" @ %i);
	%m.extent = (floor(%f * 218) + 2) @ " 3";
}

// A slider moved: its 0 to 1 position, to the line's steps.
function SkyPicker::Slide(%i) {
	$SkyPicker::Fresh = false;
	%min = $SkyPicker::Min[%i];
	%step = $SkyPicker::Step[%i];
	%v = %min + floor(Control::getValue("SkyPickerS" @ %i) * ($SkyPicker::Max[%i] - %min) / %step + 0.5) * %step;
	$SkyPicker::Line = %i;
	if (%v != MarmaladeSkies::Get($SkyPicker::Get[%i]))
		SkyPicker::Set(%i, %v);
	else
		SkyPicker::Draw();
	SkyPicker::PlaceMark(%i);
}

function SkyPicker::Flip(%i) {
	$SkyPicker::Fresh = false;
	$SkyPicker::Line = %i;
	SkyPicker::Set(%i, 1 - MarmaladeSkies::Get($SkyPicker::Get[%i]));
}

// ---- opening and closing ----

// Redraws once a second while open: auto-cycle and loading skies change the list on their own.
function SkyPicker::Loop() {
	if (!$SkyPicker::KeysPushed)
		return;
	SkyPicker::Draw();
	Schedule::Add("SkyPicker::Loop();", 1);
}

function SkyPicker::Open() {
	if ($SkyPicker::KeysPushed)
		return;
	// The terrain menu uses the arrow keys too, so only one is open at a time.
	if ($TerrainPicker::KeysPushed)
		TerrainPicker::Close();
	$SkyPicker::KeysPushed = true;
	%name = "SkyPicker::Hud";
	%w = $SkyPicker::W;
	%h = $SkyPicker::H;
	if ($SkyPicker::Window) {
		SkyPicker::MakeWindow();
		%name = "SkyPickerWin";
		%w = $SkyPicker::WinW;
		%h = $SkyPicker::WinH;
	}
	// Until the HUD has been moved, place it low in the middle of the screen. Hud.cs saves every HUD's
	// position whenever the play screen closes, so an unmoved one is saved at the top left corner.
	%saved = $pref::hudPositions[%name];
	if (%saved == "" || String::findSubStr(%saved, "0 0||") == 0) {
		// The HUD places itself from fracPos, a fraction of the space left around it.
		%size = Control::getExtent("playGui");
		%y = floor(getWord(%size, 1) * 0.68);
		%handle = $Hud::Huds[%name];
		%handle.position = floor((getWord(%size, 0) - %w) / 2) @ " " @ %y;
		%handle.fracPos = "0.5 " @ (%y / (getWord(%size, 1) - %h)) @ " 0";
	}
	pushActionMap("skypicker.sae");
	if ($SkyPicker::Window) {
		HudPanel::expand($SkyPicker::Panel);
		HudPanel::show($SkyPicker::Panel);
		$SkyPicker::Fresh = true; // the keys first
		SkyPicker::ShowTab($SkyPicker::RowTab[$SkyPicker::Line]);
		cursorOn(MainWindow);
	// A new slider's track length is only known once it has been drawn (FGSlider::onPreRender sets it; onAdd
	// runs before the size is applied), so a value set before that sits at the left end: set them again.
		schedule("SkyPicker::PlaceSliders();", 0.1);
	}
	else
		Control::setVisible("SkyPicker::Hud", true);
	SkyPicker::Loop();
}

function SkyPicker::Close() {
	if (!$SkyPicker::KeysPushed)
		return;
	$SkyPicker::KeysPushed = false;
	$SkyPicker::Entry = "";
	popActionMap("skypicker.sae");
	Schedule::Cancel("SkyPicker::Loop();");
	if ($SkyPicker::Window) {
		HudPanel::hide($SkyPicker::Panel);
		cursorOff(MainWindow);
	}
	else
		Control::setVisible("SkyPicker::Hud", false);
	MarmaladeSkies::Save();
}

// The Options bind ("Sky menu"). The default key (alt k) runs SkyPicker::DefaultKey instead, so the first press of an
// Options key shows the player has their own, and the default key is retired for good.
function SkyPicker::Toggle() {
	$pref::SkyPicker::OwnKey = true;
	SkyPicker::PopToggle();
	SkyPicker::OpenOrClose();
}

function SkyPicker::DefaultKey() {
	if (!$pref::SkyPicker::OwnKey)
		SkyPicker::OpenOrClose();
}

// What the hint says closes the menu.
function SkyPicker::CloseKey() {
	if ($pref::SkyPicker::OwnKey)
		return "your menu key";
	return $SkyPicker::KeyMod @ " " @ $SkyPicker::Key;
}

function SkyPicker::OpenOrClose() {
	if ($SkyPicker::KeysPushed)
		SkyPicker::Close();
	else if ($MarmaladeSkies::Loaded != "True")
		echo("SkyPicker: MarmaladeSkies.dll is not loaded.");
	else
		SkyPicker::Open();
}

// For the bind entries and the window's arrows: steps through skies and keeps the picker's text in step if it is open.
function SkyPicker::Step(%by) {
	$SkyPicker::Fresh = false;
	if ($MarmaladeSkies::Loaded != "True")
		return;
	if (%by > 0)
		MarmaladeSkies::Next();
	else
		MarmaladeSkies::Prev();
	if ($SkyPicker::KeysPushed)
		SkyPicker::Draw();
}

function SkyPicker::onConnected() {
	if (!$SkyPicker::TogglePushed && !$pref::SkyPicker::OwnKey) {
		pushActionMap("skypickerToggle.sae");
		$SkyPicker::TogglePushed = true;
	}
}

function SkyPicker::PopToggle() {
	if ($SkyPicker::TogglePushed)
		popActionMap("skypickerToggle.sae");
	$SkyPicker::TogglePushed = false;
}

function SkyPicker::onLeaveServer() {
	SkyPicker::Close();
	SkyPicker::PopToggle();
}

function SkyPicker::Wake() {}

function SkyPicker::Init() {
	if ($SkyPicker::Ready)
		return;
	$SkyPicker::Ready = true;
	$SkyPicker::Line = 0;
	// The window needs t1-script-libs (the release zip has the parts it uses in config\libs); it is made
	// on first open. The library loads itself here unless autoexec.cs already ran libs\lib.cs.
	$SkyPicker::Window = false;
	if (!isFunction("import") && isFile("config\\libs\\lib.cs"))
		exec("libs\\lib.cs");
	if (isFunction("import"))
		$SkyPicker::Window = import("std.hud");
	if (!$SkyPicker::Window) {
		Hud::New::Shaded("SkyPicker::Hud", 0, 0, $SkyPicker::W, $SkyPicker::H, SkyPicker::Wake, SkyPicker::Close);
		Control::setVisible("SkyPicker::Hud", false);
		newObject("SkyPicker::Labels", FearGuiFormattedText, 8, 6, 124, $SkyPicker::H - 6);
		newObject("SkyPicker::Values", FearGuiFormattedText, 134, 6, $SkyPicker::W - 138, $SkyPicker::H - 6);
		Hud::Add("SkyPicker::Hud", "SkyPicker::Labels");
		Hud::Add("SkyPicker::Hud", "SkyPicker::Values");
	}

	// Own maps: newActionMap clears an existing map, so never reuse playMap.sae.
	newActionMap("skypickerToggle.sae");
	bindCommand(keyboard0, make, $SkyPicker::KeyMod, $SkyPicker::Key, TO, "SkyPicker::DefaultKey();");
	newActionMap("skypicker.sae");
	bindCommand(keyboard0, make, "up", TO, "SkyPicker::Move(-1);");
	bindCommand(keyboard0, make, "down", TO, "SkyPicker::Move(1);");
	bindCommand(keyboard0, make, "left", TO, "SkyPicker::Change(-1);");
	bindCommand(keyboard0, make, "right", TO, "SkyPicker::Change(1);");
	for (%d = 0; %d < 10; %d++) {
		bindCommand(keyboard0, make, %d, TO, "SkyPicker::Key(" @ %d @ ");");
		bindCommand(keyboard0, make, "numpad" @ %d, TO, "SkyPicker::Key(" @ %d @ ");");
	}
	bindCommand(keyboard0, make, "period", TO, "SkyPicker::Key(\".\");");
	bindCommand(keyboard0, make, "decimal", TO, "SkyPicker::Key(\".\");");
	bindCommand(keyboard0, make, "-", TO, "SkyPicker::Key(\"-\");");
	bindCommand(keyboard0, make, "numpad-", TO, "SkyPicker::Key(\"-\");");
	bindCommand(keyboard0, make, "backspace", TO, "SkyPicker::Back();");
	bindCommand(keyboard0, make, "enter", TO, "SkyPicker::Enter();");
	bindCommand(keyboard0, make, "numpadenter", TO, "SkyPicker::Enter();");
	Event::Attach(eventConnected, SkyPicker::onConnected);
	Event::Attach(eventLeaveServer, SkyPicker::onLeaveServer);
}

// Entries in Options > binds, which players can set to any key.
function SkyPicker::BindInit()
  after GameBinds::Init {
	$GameBinds::CurrentMapHandle = GameBinds::GetActionMap2("actionMap.sae");
	$GameBinds::CurrentMap = "actionMap.sae";
	GameBinds::addBindCommand("Sky menu", "SkyPicker::Toggle();");
	GameBinds::addBindCommand("Custom skies on/off", "MarmaladeSkies::Toggle();");
	GameBinds::addBindCommand("Next sky", "SkyPicker::Step(1);");
	GameBinds::addBindCommand("Previous sky", "SkyPicker::Step(-1);");
}

SkyPicker::Init();
