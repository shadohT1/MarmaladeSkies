// hud.cs  -  on-screen HUD pieces for classes.
//
// This sits on top of the HUD manager script most T1 setups already load
// (the one with Hud::New, Hud::New::Shaded and Hud::Add). It does not replace
// it. If that script is missing you get a message when a panel is created.
//
// Start with HudBox: a box on screen with text in it. Most HUDs need nothing else.
//
//   %box = Obj::named("MyHud", "HudBox", 400, 8, 260, 80);
//   HudBox::setText(%box, "hello");
//
//   HudBox::setText(%box, text)    change the text (HudText:: tags work)
//   HudBox::getText(%box)  HudBox::clear(%box)
//   HudBox::show(%box)     HudBox::hide(%box)
//   HudBox::attach(%box)   add it to the play screen right now (rarely needed, see Notes)
//
// A fifth number makes the background clear instead of dark: ..., 200, 40, 0).
//
// For more control there are three smaller pieces HudBox is built from:
//
//   HudPanel   a box on screen            Obj::named("Key", "HudPanel", x, y, w, h, shaded)
//   HudLabel   one block of text in it    Obj::named("Key", "HudLabel", panel, x, y, w, h)
//   HudLines   a stack of lines that      Obj::named("Key", "HudLines", panel, x, y, w, count)
//              scroll like a feed
//
// and a few text helpers:
//
//   HudText::color(2)            "<f2>"   font/color 2, as used in CTFHud
//   HudText::escape(%name)       makes player names safe inside HUD text
//   HudText::image(%path, 3, 3)  "<b3,3:path>"  a bitmap inside text
//
// Running a script again
//   Re-running a script is normal while you fix it, and it must not add a second
//   copy of a HUD to playGui. Give each piece a key with Obj::named (from
//   std.class) and the library keeps track of what is already loaded:
//
//       %box   = Obj::named("MyHud", "HudBox", 400, 8, 260, 160);
//       %panel = Obj::named("MyPanel", "HudPanel", 440, 150, 200, 130, 1);
//       %label = Obj::named("MyPanelText", "HudLabel", %panel, 6, 4, 188, 124);
//
//   Run it again and you get the same box, panel and label back. Nothing is
//   created twice and nothing is added to playGui twice.
//       Obj::isLoaded("MyHud")    is it already there?
//       Obj::find("MyHud")        its id
//   The key is also the GUI object name, so use letters and digits only. Fixed
//   names also let the HUD manager remember where you dragged a panel.
//
//   Functions are redefined on every run, so fixes apply to the running HUD. A
//   panel's or label's size and position are only used the first time; to change
//   them, Obj::destroy the old one first.
//
//   Without a key (Obj::new("HudPanel", ...)) a panel gets a new name every run,
//   which is fine for something you create once.
//
// Notes
//   * HUD objects are never deleted while the game runs (the HUD manager keeps
//     a list of them). Destroying a panel or label hides it and blanks its text.
//   * Panels are added to the play screen by the HUD manager when it opens.
//     A panel adds itself to the play screen when it is created (HudPanel::attach
//     is safe to call again at any time if you ever need to).
//   * Positions are saved and restored by the HUD manager (in
//     $pref::hudPositions, by panel name), and every panel is removed when the
//     game exits.
//   * The manager calls each panel's wake and sleep function by name with no
//     arguments, which is why panels pass HudKit::noop.

$HudKit::lineHeight = 14;

// ------------------------------------------------------------
// Helpers
// ------------------------------------------------------------

// HUD functions the manager calls when the play screen opens or closes.
// Panels do not need them, but the manager insists on a name.
function HudKit::noop()
{
}

function HudKit::check()
{
    if (!isFunction("Hud::New")) {
        echo("std.hud: Hud::New was not found. Load your HUD manager script (Hud.cs) first.");
        return 0;
    }
    return 1;
}

function HudText::color(%n)
{
    return "<f" @ %n @ ">";
}

function HudText::escape(%s)
{
    return String::escapeFormatting(%s);
}

// a bitmap inside text; the two numbers are the offsets CTFHud uses (3,3)
function HudText::image(%path, %x, %y)
{
    if (String::len(%x) == 0) {
        %x = 0;
    }
    if (String::len(%y) == 0) {
        %y = 0;
    }
    return "<b" @ %x @ "," @ %y @ ":" @ %path @ ">";
}

// ------------------------------------------------------------
// HudPanel
// ------------------------------------------------------------
Class::create("HudPanel");

// Obj::new("HudPanel", x, y, width, height, shaded)
// shaded = 1 gives a dark background; leave it off for text only.
// shaded = 2 gives a titled frame: a dark panel with a thin outline inside it and the
// title sitting on the outline's top edge. Place labels inside from y = 22 down. The
// outline is green; change it with HudPanel::setColor(%panel, "r g b"), or set
// $HudKit::FrameColor before the first frame is made.
function HudPanel::init(%this, %x, %y, %w, %h, %shaded)
{
    %name = Obj::newKey();                  // set when made with Obj::named
    if (String::len(%name) == 0) {
        %name = "HudKitPanel" @ %this;
    }
    Obj::set(%this, "name", %name);
    $HudKit::LabelCount[%name] = 0;         // labels start numbering again
    Obj::set(%this, "w", %w);
    Obj::set(%this, "h", %h);

    if (!HudKit::check()) {
        return;
    }
    // Hud::New does nothing if a panel with this name already exists, so a
    // re-run reuses the same GUI object.
    if (%shaded == 1 || %shaded == 2) {
        Hud::New(%name, %x, %y, %w, %h, "HudKit::noop", "HudKit::noop", "shaded");
    }
    else {
        Hud::New(%name, %x, %y, %w, %h, "HudKit::noop", "HudKit::noop", "");
    }
    if (Control::getId(%name) == -1) {
        echo("std.hud: the HUD " @ %name @ " was not created (shaded=" @ %shaded @ ").");
    }
    Control::SetVisible(%name, true);
    HudPanel::attach(%this);                // on the play screen straight away
    if (%shaded == 2) {
        HudPanel::makeFrame(%this, %w, %h);
    }
}

function HudPanel::name(%this)
{
    return Obj::get(%this, "name");
}

function HudPanel::show(%this)
{
    %name = Obj::get(%this, "name");
    if (!Control::getVisible(%name)) {
        HudSlider::rearm();                     // leaving a game loses the tick that drags its sliders
    }
    Control::SetVisible(%name, true);
}

// Move the panel to the middle of the screen (the play screen's size and the panel's own).
// Call it when you open the panel; a panel you dragged goes back to the middle.
function HudPanel::center(%this)
{
    %obj = Control::getId(Obj::get(%this, "name"));
    %w = getWord(playGui.extent, 0);
    %h = getWord(playGui.extent, 1);
    %x = floor(%w / 2 - getWord(%obj.extent, 0) / 2);
    %y = floor(%h / 2 - getWord(%obj.extent, 1) / 2);
    %obj.position = %x @ " " @ %y;
}

// Make the panel cover the whole screen (the play screen's size). Call it each time you show
// it, so it fits if the window size changed. With the shaded look (1) it dims what is behind.
function HudPanel::fill(%this)
{
    %obj = Control::getId(Obj::get(%this, "name"));
    %obj.position = "0 0";
    %obj.extent = getWord(playGui.extent, 0) @ " " @ getWord(playGui.extent, 1);
}

// Send the panel to the back of the play screen: every other HUD draws over it and gets the
// clicks first. (The play screen draws its objects in order, and a click goes to the one on top.)
// It takes everything out of playGui and puts it back after this panel, so call it when you show
// the panel, not many times a second.
function HudPanel::toBack(%this)
{
    %handle = $Hud::Huds[Obj::get(%this, "name")];
    removeFromSet(playGui, %handle);
    %count = Group::objectCount(playGui);
    for (%i = 0; %i < %count; %i++) {
        $HudKit::Tail[%i] = Group::getObject(playGui, 0);
        removeFromSet(playGui, $HudKit::Tail[%i]);
    }
    addToSet(playGui, %handle);
    for (%i = 0; %i < %count; %i++) {
        addToSet(playGui, $HudKit::Tail[%i]);
    }
}

function HudPanel::hide(%this)
{
    Control::SetVisible(Obj::get(%this, "name"), false);
}

// Add the panel to the play screen right now. It is never added twice, however
// many times you call it.
function HudPanel::attach(%this)
{
    %name = Obj::get(%this, "name");
    %handle = $Hud::Huds[%name];
    removeFromSet(playGui, %handle);     // so it is never in the set twice
    addToSet(playGui, %handle);
    $HudKit::Attached[%name] = 1;
}

// The extra pieces of a titled frame, each a child of the panel, so the HUD manager
// owns them all: the content outline, and above it a small title box (a tab) whose
// bottom edge sits on the outline's top line. Created once, so running again is safe.
function HudPanel::makeFrame(%this, %w, %h)
{
    %name = Obj::get(%this, "name");
    %outline = %name @ "Outline";
    Obj::set(%this, "outline", %outline);
    Obj::set(%this, "tab", "");
    Obj::set(%this, "w", %w);
    Obj::set(%this, "h", %h);
    if ($HudKit::LabelMade[%outline] != 1) {
        $HudKit::LabelMade[%outline] = 1;
        %color = HudKit::color($HudKit::FrameColor);
        if (String::len(%color) == 0) {
            %color = "0.172549 0.6 0.070588";
        }
        $HudKit::TabColor[%name] = %color;
        %o = newObject(%outline, FearGui::FGControl, 8, 20, %w - 16, %h - 28);
        HudKit::addChild(%name, %outline);
        %o.border = "True";
        %o.borderColor = %color;
    }
    HudPanel::setTitle(%this, "");
}

// Set the title. The title box grows or shrinks to fit it; a title too long for the panel
// is cut with "...". Panels need a width of at least 150. Needs std.textfit.
function HudPanel::setTitle(%this, %title)
{
    %name = Obj::get(%this, "name");
    %tab = %name @ "Tab";
    %text = %name @ "TabText";
    if (String::len(%title) == 0 && $HudKit::LabelMade[%tab] != 1) {
        return;
    }
    if ($HudKit::LabelMade[%tab] != 1) {
        $HudKit::LabelMade[%tab] = 1;
        %w = Obj::get(%this, "w");
        %shown = Text::fit(%title, %w - 96);
        %tw = Text::width(%shown) + 14;
        %path = "playGui\\" @ %name;
        // The tab, the close box and what is on them are added straight to the panel (not
        // through HudKit::addChild), so a minimize never hides them.
        %t = newObject(%tab, FearGui::FGControl, 24, 2, %tw, 18);
        addToSet(%path, %tab);               // props after adding
        %t.border = "True";
        %t.borderColor = $HudKit::TabColor[%name];
        %t.opaque = "True";
        %t.fillColor = "0 0 0";
        newObject(%text, FearGuiFormattedText, 32, 2, %tw - 10, 16);   // 7 pixels each side (checked on screen)
        addToSet(%path, %text);
        // the close box: top right, bottom edge on the outline's top line, right edge
        // lined up with the outline's right edge
        %cx = %w - 8 - 22;
        %x = newObject(%name @ "CloseBox", FearGui::FGControl, %cx, 2, 22, 18);
        addToSet(%path, %name @ "CloseBox");
        %x.border = "True";
        %x.borderColor = $HudKit::TabColor[%name];
        %x.opaque = "True";
        %x.fillColor = "0 0 0";
        newObject(%name @ "CloseX", FearGuiFormattedText, %cx + 8, 1, 12, 16);   // the x sits 2 pixels higher than the -
        addToSet(%path, %name @ "CloseX");
        Control::SetValue(%name @ "CloseX", HudText::color(2) @ "x");
        // the minimize box (-), just left of the close box
        %mx = %cx - 22;
        %m = newObject(%name @ "MinBox", FearGui::FGControl, %mx, 2, 22, 18);
        addToSet(%path, %name @ "MinBox");
        %m.border = "True";
        %m.borderColor = $HudKit::TabColor[%name];
        %m.opaque = "True";
        %m.fillColor = "0 0 0";
        newObject(%name @ "MinText", FearGuiFormattedText, %mx + 8, 3, 12, 16);
        addToSet(%path, %name @ "MinText");
        Control::SetValue(%name @ "MinText", HudText::color(2) @ "-");
        // the click layers go on top: - (minimize) and x (close)
        %b = newObject(%name @ "TabBtn", FearGui::FGUniversalButton, %mx + 1, 3, 20, 16);
        addToSet(%path, %name @ "TabBtn");
        %b.active = "True";
        %b.consoleCommand = "HudPanel::toggle(" @ %this @ ");";
        %c = newObject(%name @ "TabClose", FearGui::FGUniversalButton, %cx + 1, 3, 20, 16);
        addToSet(%path, %name @ "TabClose");
        %c.active = "True";
        %c.consoleCommand = "HudPanel::close(" @ %this @ ");";
        $HudKit::TabWidth[%name] = %tw;
    }
    Obj::set(%this, "tab", %text);
    Obj::set(%this, "title", %title);
    // fit the title box to the text, every time the title changes
    %shown = Text::fit(%title, Obj::get(%this, "w") - 96);
    %tw = Text::width(%shown) + 14;
    %t = Control::getId(%tab);
    %t.extent = %tw @ " 18";
    %x = Control::getId(%text);
    %x.extent = (%tw - 10) @ " 16";
    Control::SetValue(%text, HudText::color(2) @ HudText::escape(%shown));
}

// Minimize: hide everything in the panel but the title tab. Click the - box to toggle,
// or call these yourself. A panel that is shown again with HudPanel::show keeps its state.
function HudPanel::collapse(%this)
{
    HudPanel::setOpen(%this, 0);
}

function HudPanel::expand(%this)
{
    HudPanel::setOpen(%this, 1);
}

function HudPanel::toggle(%this)
{
    HudPanel::setOpen(%this, Obj::get(%this, "collapsed") == 1);
}

function HudPanel::setOpen(%this, %open)
{
    %name = Obj::get(%this, "name");
    if (%open == 1) {
        Obj::set(%this, "collapsed", 0);
    }
    else {
        Obj::set(%this, "collapsed", 1);
    }
    %n = $HudKit::KidCount[%name];
    for (%i = 0; %i < %n; %i++) {
        %kid = $HudKit::Kid[%name @ "_" @ %i];
        Control::SetVisible(%kid, %open == 1 && HudKit::onPage(%name, %kid));
    }
    Control::SetVisible(%name @ "Outline", %open == 1);
    // the shaded background shrinks to the title row when minimized, and grows back
    %c = Control::getId(%name);
    if (%open == 1) {
        %c.extent = Obj::get(%this, "w") @ " " @ Obj::get(%this, "h");
    }
    else {
        %c.extent = Obj::get(%this, "w") @ " 22";
    }
}

// The x in the top right corner. It hides the panel, then calls your function if you set one with
// HudPanel::onClose(%panel, "Function", arg); the function gets (arg).
function HudPanel::onClose(%this, %fn, %arg)
{
    Obj::set(%this, "closeFn", %fn);
    Obj::set(%this, "closeArg", %arg);
}

function HudPanel::close(%this)
{
    HudPanel::hide(%this);
    %fn = Obj::get(%this, "closeFn");
    if (String::len(%fn) > 0) {
        Fn::call(%fn, Obj::get(%this, "closeArg"));
    }
}

// Change the color of a frame's outline: HudPanel::setColor(%panel, "0.2 0.7 1").
// Each number is 0 to 1: red, green, blue.
function HudPanel::setColor(%this, %rgb)
{
    %rgb = HudKit::color(%rgb);
    %o = Control::getId(Obj::get(%this, "outline"));
    %o.borderColor = %rgb;
    $HudKit::TabColor[Obj::get(%this, "name")] = %rgb;
    %t = Control::getId(Obj::get(%this, "name") @ "Tab");
    if (%t != -1) {
        %t.borderColor = %rgb;
    }
    %m = Control::getId(Obj::get(%this, "name") @ "MinBox");
    if (%m != -1) {
        %m.borderColor = %rgb;
    }
    %x = Control::getId(Obj::get(%this, "name") @ "CloseBox");
    if (%x != -1) {
        %x.borderColor = %rgb;
    }
}

// Add a picture to a panel: a bitmap control (resource tag %tag, for example "IDBMP_MY_PIC"),
// clear at first. Show it with HudKit::alpha; stretch it with HudKit::fit; change what it
// shows with HudKit::image. It does not set "transparent": with that on, a changed picture
// stops showing at a low alpha.
function HudKit::picture(%panelName, %name, %tag)
{
    newObject(%name, FearGui::FGBitmapCtrl, 0, 0, 800, 600);
    HudKit::addChild(%panelName, %name);
    %f = Control::getId(%name);
    %f.alpha = "0";
    HudKit::image(%name, %tag);
}

// Change the picture a bitmap control shows: HudKit::image("MyFade", "IDBMP_OTHER"). The tag
// goes through a variable first, because the game wants a plain string here.
function HudKit::image(%name, %tag)
{
    %f = Control::getId(%name);
    %f.bmpTag = %tag;
}

// A picture over the whole game view, behind every HUD, so the HUDs stay bright and clickable.
// HudKit::overlay("Dim", "IDBMP_DIM_PIC", 0.4) shows it (the first call makes it) and calling it
// again changes the picture or the alpha; HudKit::overlayOff("Dim") hides it. Call it from a
// function that runs after the game has started, not while the script is loading.
function HudKit::overlay(%name, %tag, %alpha)
{
    %panel = Obj::named(%name @ "Panel", "HudPanel", 0, 0, 800, 600, 0);
    if ($HudKit::OverlayMade[%name] != 1) {
        $HudKit::OverlayMade[%name] = 1;
        HudKit::picture(%name @ "Panel", %name @ "Image", %tag);
    }
    HudPanel::fill(%panel);
    HudKit::image(%name @ "Image", %tag);
    HudKit::fit(%name @ "Image");
    HudKit::alpha(%name @ "Image", %alpha);
    HudPanel::show(%panel);
    HudPanel::toBack(%panel);
}

function HudKit::overlayOff(%name)
{
    HudPanel::hide(Obj::named(%name @ "Panel"));
}

// Stretch a control over the whole play screen, at the screen's size right now.
function HudKit::fit(%name)
{
    %f = Control::getId(%name);
    %f.position = "0 0";
    %f.extent = playGui.extent;
}

// A color for a control's fillColor or borderColor. Give a hex color ("#f08020" or "f08020") or
// a Tribes color ("0.94 0.5 0.12", returned as it is); you get the Tribes "r g b" back.
function HudKit::color(%in)
{
    if (String::getSubStr(%in, 0, 1) == "#") {
        %in = String::getSubStr(%in, 1, 6);
    }
    if (String::len(%in) != 6) {
        return %in;
    }
    %r = HudKit::byte(String::getSubStr(%in, 0, 2)) / 255;
    %g = HudKit::byte(String::getSubStr(%in, 2, 2)) / 255;
    %b = HudKit::byte(String::getSubStr(%in, 4, 2)) / 255;
    return %r @ " " @ %g @ " " @ %b;
}

// The other way: a Tribes color ("0.94 0.5 0.12") as hex ("f08020").
function HudKit::hex(%rgb)
{
    %out = "";
    for (%i = 0; %i < 3; %i++) {
        %v = floor(getWord(%rgb, %i) * 255 + 0.5);
        %out = %out @ String::getSubStr("0123456789abcdef", floor(%v / 16), 1) @ String::getSubStr("0123456789abcdef", %v % 16, 1);
    }
    return %out;
}

// two hex digits as a number from 0 to 255
function HudKit::byte(%two)
{
    %n = 0;
    for (%i = 0; %i < 2; %i++) {
        %c = String::getSubStr(%two, %i, 1);
        %d = String::findSubStr("0123456789abcdef", %c);
        if (%d < 0) {
            %d = 10 + String::findSubStr("ABCDEF", %c);
        }
        %n = %n * 16 + %d;
    }
    return %n;
}

// Set how see-through any control is: 0 is invisible, 1 is solid. Works on a picture
// (FGBitmapCtrl) you added to a panel; give its name, the way HudKit::addChild does.
function HudKit::alpha(%name, %value)
{
    Control::getId(%name).alpha = %value;
}

// Add a child (a label) to a panel. A panel that is on the play screen is found by
// its full path (playGui\Name), the way FlappyBird adds to its container; one that
// is not yet on the screen is found by its plain name.
function HudKit::addChild(%panelName, %child)
{
    if ($HudKit::IsTab[%panelName] == 1) {
        addToSet(Control::getId(%panelName), %child);       // inside the tab's own area
        return;
    }
    %n = $HudKit::KidCount[%panelName] + 0;
    $HudKit::Kid[%panelName @ "_" @ %n] = %child;
    $HudKit::KidCount[%panelName] = %n + 1;
    if ($HudKit::Attached[%panelName] == 1) {
        addToSet("playGui\\" @ %panelName, %child);
    }
    else {
        Hud::Add(%panelName, %child);
    }
}

function HudPanel::onDestroy(%this)
{
    HudPanel::hide(%this);
}

// ------------------------------------------------------------
// HudLabel
// ------------------------------------------------------------
Class::create("HudLabel");

// Obj::new("HudLabel", panel, x, y, width, height)
function HudLabel::init(%this, %panel, %x, %y, %w, %h)
{
    %panelName = Obj::get(%panel, "name");
    %name = Obj::newKey();                  // set when made with Obj::named
    if (String::len(%name) == 0) {
        %n = $HudKit::LabelCount[%panelName];
        $HudKit::LabelCount[%panelName] = %n + 1;
        %name = %panelName @ "L" @ %n;
    }
    Obj::set(%this, "name", %name);
    Obj::set(%this, "panel", %panel);

    if (!HudKit::check()) {
        return;
    }
    // create the GUI label only once
    if ($HudKit::LabelMade[%name] != 1) {
        $HudKit::LabelMade[%name] = 1;
        newObject(%name, FearGuiFormattedText, %x, %y, %w, %h);
        HudKit::addChild(%panelName, %name);
    }
}

// Text can use the color and bitmap tags from HudText::.
function HudLabel::setText(%this, %text)
{
    Obj::set(%this, "text", %text);
    Control::SetValue(Obj::get(%this, "name"), %text);
}

function HudLabel::getText(%this)
{
    return Obj::get(%this, "text");
}

function HudLabel::clear(%this)
{
    HudLabel::setText(%this, "");
}

function HudLabel::onDestroy(%this)
{
    HudLabel::clear(%this);
}

// ------------------------------------------------------------
// HudButton: a label that can be clicked
// ------------------------------------------------------------
// Built from two stock controls: a text label, and over it an unskinned
// FGUniversalButton that runs the click command (the game's own screens use this type
// for every button; a menu item control only highlights and never runs a command).
// The label goes UNDER the button: a label on top would swallow the click. The button
// is see-through, so the text shows. It needs the mouse on the screen (cursorOn).
Class::create("HudButton");

// Obj::named("Key", "HudButton", panel, x, y, width, height)
// then HudButton::setLabel(%b, "Label") and HudButton::onClick(%b, "Function", arg).
// A click calls Function(arg, label).
function HudButton::init(%this, %panel, %x, %y, %w, %h)
{
    %panelName = Obj::get(%panel, "name");
    %name = Obj::newKey();                  // set when made with Obj::named
    if (String::len(%name) == 0) {
        %n = $HudKit::LabelCount[%panelName];
        $HudKit::LabelCount[%panelName] = %n + 1;
        %name = %panelName @ "B" @ %n;
    }
    Obj::set(%this, "name", %name);
    Obj::set(%this, "text", %name @ "T");
    Obj::set(%this, "align", "left");

    if (!HudKit::check()) {
        return;
    }
    // create the GUI controls only once: the label first, then the button over it
    if ($HudKit::LabelMade[%name] != 1) {
        $HudKit::LabelMade[%name] = 1;
        newObject(%name @ "T", FearGuiFormattedText, %x + 2, %y + 2, %w - 4, %h - 2);
        HudKit::addChild(%panelName, %name @ "T");
        %b = newObject(%name, FearGui::FGUniversalButton, %x, %y, %w, %h);
        HudKit::addChild(%panelName, %name);
        %b.active = "True";
        %b.selectBorderColor = "1 1 1";
        %b.consoleCommand = "HudButton::click(" @ %this @ ");";
    }
    HudButton::setLabel(%this, "");
}

// The text. Plain text: no color tags.
function HudButton::setLabel(%this, %label)
{
    Obj::set(%this, "label", %label);
    %tag = "";
    %where = Obj::get(%this, "align");
    if (%where == "center") {
        %tag = "<jc>";
    }
    if (%where == "right") {
        %tag = "<jr>";
    }
    Control::SetValue(Obj::get(%this, "text"), %tag @ HudText::color(1) @ HudText::escape(%label));
}

function HudButton::getLabel(%this)
{
    return Obj::get(%this, "label");
}

// Change what a click does.
function HudButton::onClick(%this, %fn, %arg)
{
    Obj::set(%this, "fn", %fn);
    Obj::set(%this, "arg", %arg);
}

// "left" (the default), "center" or "right"
function HudButton::align(%this, %where)
{
    Obj::set(%this, "align", %where);
    HudButton::setLabel(%this, Obj::get(%this, "label"));
}

// Called by the game when the button is clicked.
function HudButton::click(%this)
{
    %fn = Obj::get(%this, "fn");
    if (String::len(%fn) > 0) {
        Fn::call(%fn, Obj::get(%this, "arg"), Obj::get(%this, "label"));
    }
}

function HudButton::onDestroy(%this)
{
    HudButton::setLabel(%this, "");
    Obj::set(%this, "fn", "");
}


// ------------------------------------------------------------
// HudBoxButton: a clickable box with a border and centered text (the look of a tab)
// ------------------------------------------------------------
//   %b = Obj::named("YesBtn", "HudBoxButton", %panel, x, y, width, "Yes");
//   HudBoxButton::onClick(%b, "MyMod::yes", arg);       // MyMod::yes(arg, label)
//   HudBoxButton::setOn(%b, 1);                         // 1 fills it green, 0 black again
//   HudBoxButton::setLabel(%b, "Yes!");
// The border is the panel's frame color. The box is 20 pixels high. Like HudButton, it needs
// the mouse on. It is made of a bordered box, the text, and an empty HudButton on top that
// catches the click.
Class::create("HudBoxButton");

function HudBoxButton::init(%this, %panel, %x, %y, %w, %label)
{
    %key = Obj::newKey();                   // read first: the objects below use keys too
    if (String::len(%key) == 0) {
        %key = "HudKitBoxButton" @ %this;
    }
    %pn = Obj::get(%panel, "name");
    Obj::set(%this, "key", %key);
    Obj::set(%this, "x", %x);
    Obj::set(%this, "y", %y);
    Obj::set(%this, "w", %w);
    Obj::set(%this, "box", %key @ "Box");
    if (HudKit::check() && $HudKit::LabelMade[%key @ "Box"] != 1) {
        $HudKit::LabelMade[%key @ "Box"] = 1;
        %o = newObject(%key @ "Box", FearGui::FGControl, %x, %y, %w, 20);
        HudKit::addChild(%pn, %key @ "Box");
        %o.border = "True";
        %o.opaque = "True";
        %o.fillColor = "0 0 0";
        %c = $HudKit::TabColor[%pn];
        if (String::len(%c) == 0) {
            %c = HudKit::color($HudKit::FrameColor);
        }
        if (String::len(%c) == 0) {
            %c = "0.172549 0.6 0.070588";
        }
        %o.borderColor = %c;
    }
    // the text is its own label at an exact spot (the center tag does not center in a small
    // label); the button goes on top of it, with no text, so a click anywhere on the box is caught
    %t = Obj::named(%key @ "Text", "HudLabel", %panel, %x + 2, %y + 1, %w - 4, 16);
    Obj::set(%this, "text", %t);
    %b = Obj::named(%key @ "Click", "HudButton", %panel, %x + 1, %y + 1, %w - 2, 18);
    HudButton::onClick(%b, "HudBoxButton::click", %this);
    Obj::set(%this, "button", %b);
    HudBoxButton::setLabel(%this, %label);
}

// the label, centered in the box
function HudBoxButton::setLabel(%this, %label)
{
    Obj::set(%this, "label", %label);
    %tw = Text::width(%label);
    %l = Control::getId(Obj::get(Obj::get(%this, "text"), "name"));
    %l.position = (Obj::get(%this, "x") + floor((Obj::get(%this, "w") - %tw) / 2)) @ " " @ (Obj::get(%this, "y") + 1);
    HudLabel::setText(Obj::get(%this, "text"), HudText::color(1) @ HudText::escape(%label));
}

function HudBoxButton::getLabel(%this)
{
    return Obj::get(%this, "label");
}

// 1 fills the box green (the one that is chosen), 0 makes it black
// the color of edges, bars and knobs: $HudKit::FrameColor, or green
function HudKit::edgeColor()
{
    %c = HudKit::color($HudKit::FrameColor);
    if (String::len(%c) == 0) {
        return "0.172549 0.6 0.070588";
    }
    return %c;
}

// a filled box with an edge (no edge when %edge is "")
function HudKit::box(%panelName, %name, %x, %y, %w, %h, %fill, %edge)
{
    newObject(%name, FearGui::FGControl, %x, %y, %w, %h);
    HudKit::addChild(%panelName, %name);
    %o = Control::getId(%name);
    %o.opaque = "True";
    %o.fillColor = %fill;
    if (String::len(%edge) > 0) {
        %o.border = "True";
        %o.borderColor = %edge;
    }
}

// the fill of a chosen box button or tab: green unless $HudKit::OnColor is set
function HudKit::onColor()
{
    if (String::len($HudKit::OnColor) == 0) {
        return "0 0.27 0.08";
    }
    return HudKit::color($HudKit::OnColor);
}

function HudBoxButton::setOn(%this, %on)
{
    %o = Control::getId(Obj::get(%this, "box"));
    if (%on == 1) {
        %o.fillColor = HudKit::onColor();
    }
    else {
        %o.fillColor = "0 0 0";
    }
}

function HudBoxButton::onClick(%this, %fn, %arg)
{
    Obj::set(%this, "fn", %fn);
    Obj::set(%this, "arg", %arg);
}

function HudBoxButton::click(%this, %label)
{
    %fn = Obj::get(%this, "fn");
    if (String::len(%fn) > 0) {
        Fn::call(%fn, Obj::get(%this, "arg"), Obj::get(%this, "label"));
    }
}

function HudBoxButton::onDestroy(%this)
{
    Obj::set(%this, "fn", "");
    HudLabel::setText(Obj::get(%this, "text"), "");
}

// ------------------------------------------------------------
// HudTabs: a row of tabs along the top of a panel; each tab is its own area
// ------------------------------------------------------------
//   %tabs  = Obj::named("MyTabs", "HudTabs", %panel, 14, 28);          // x and y of the tab row
//   %rules = HudTabs::add(%tabs, "Rules");                              // a tab: the first shows at once
//   %opts  = HudTabs::add(%tabs, "Options");
//   %label = Obj::named("RulesText", "HudLabel", %rules, 0, 0, 300, 14);    // on the Rules tab
//   %check = Obj::named("OptBtn", "HudButton", %opts, 0, 0, 200, 16);       // on the Options tab
//   HudTabs::select(%tabs, "Options");                                  // also what a click does
// A tab is used like a panel: pass it where a HudLabel, HudButton or HudLines asks for its
// panel. Its x and y count from the top left corner of the tab's own area, which starts 26
// pixels under the row and fills the rest of the panel. Switching hides one area and shows the
// other, so every control on a tab comes and goes together.
Class::create("HudTabs");

function HudTabs::init(%this, %panel, %x, %y)
{
    %key = Obj::newKey();                   // read first: the objects below use keys too
    if (String::len(%key) == 0) {
        %key = "HudKitTabs" @ %this;
    }
    Obj::set(%this, "key", %key);
    Obj::set(%this, "panel", %panel);
    Obj::set(%this, "x", %x);
    Obj::set(%this, "y", %y);
    Obj::set(%this, "nextx", %x);
    Obj::set(%this, "n", 0);
    Obj::set(%this, "cur", 0);
}

// the tab's number from its label or its number; 0 if there is none
function HudTabs::index(%this, %tab)
{
    %n = Obj::get(%this, "n");
    for (%i = 1; %i <= %n; %i++) {
        if (Str::eq(Obj::get(%this, "label" @ %i), %tab)) {
            return %i;
        }
    }
    if (%tab >= 1 && %tab <= %n) {
        return floor(%tab);
    }
    return 0;
}

// Returns the tab, to give to labels, buttons and lines as their panel.
function HudTabs::add(%this, %label)
{
    %found = HudTabs::index(%this, %label);
    if (%found > 0 && Str::eq(Obj::get(%this, "label" @ %found), %label)) {
        return Obj::get(%this, "tab" @ %found);     // running the script again adds nothing twice
    }
    %i = Obj::get(%this, "n") + 1;
    Obj::set(%this, "n", %i);
    Obj::set(%this, "label" @ %i, %label);
    %panel = Obj::get(%this, "panel");
    %x = Obj::get(%this, "nextx");
    %y = Obj::get(%this, "y");
    %w = Text::width(%label) + 28;
    if (%w < 70) {
        %w = 70;
    }
    %b = Obj::named(Obj::get(%this, "key") @ "H" @ %i, "HudBoxButton", %panel, %x, %y, %w, %label);
    HudBoxButton::onClick(%b, "HudTabs::pick", %this @ " " @ %i);
    Obj::set(%this, "btn" @ %i, %b);
    Obj::set(%this, "nextx", Obj::get(%this, "nextx") + %w + 4);
    %tab = Obj::named(Obj::get(%this, "key") @ "P" @ %i, "HudTab", %panel, Obj::get(%this, "y") + 26, %i);
    Obj::set(%this, "tab" @ %i, %tab);
    if (%i == 1) {
        Obj::set(%this, "cur", 1);
        $HudKit::Cur[Obj::get(%panel, "name")] = 1;
    }
    HudTabs::draw(%this);
    HudKit::applyPages(%panel);
    return %tab;
}

function HudTabs::pick(%arg, %label)
{
    HudTabs::select(getWord(%arg, 0), getWord(%arg, 1));
}

function HudTabs::draw(%this)
{
    %n = Obj::get(%this, "n");
    for (%i = 1; %i <= %n; %i++) {
        HudBoxButton::setOn(Obj::get(%this, "btn" @ %i), %i == Obj::get(%this, "cur"));
    }
}

function HudTabs::select(%this, %tab)
{
    %i = HudTabs::index(%this, %tab);
    if (%i == 0) {
        return;
    }
    %panel = Obj::get(%this, "panel");
    Obj::set(%this, "cur", %i);
    $HudKit::Cur[Obj::get(%panel, "name")] = %i;
    HudTabs::draw(%this);
    HudKit::applyPages(%panel);
    %fn = Obj::get(%this, "fn");
    if (String::len(%fn) > 0) {
        Fn::call(%fn, Obj::get(%this, "arg"), Obj::get(%this, "label" @ %i));
    }
}

// the label of the tab that shows now
function HudTabs::current(%this)
{
    return Obj::get(%this, "label" @ Obj::get(%this, "cur"));
}

// called with (arg, label) each time the tab changes
function HudTabs::onSelect(%this, %fn, %arg)
{
    Obj::set(%this, "fn", %fn);
    Obj::set(%this, "arg", %arg);
}

function HudTabs::onDestroy(%this)
{
    Obj::set(%this, "fn", "");
}

// One tab's area: a plain container in the panel (SimGui::Control, like a game's own screens
// use). Labels, buttons and lines made with the tab as their panel are put inside it.
Class::create("HudTab");

// Obj::named("Key", "HudTab", panel, y, number)
function HudTab::init(%this, %panel, %y, %number)
{
    %name = Obj::newKey();
    if (String::len(%name) == 0) {
        %name = "HudKitTab" @ %this;
    }
    Obj::set(%this, "name", %name);
    Obj::set(%this, "panel", %panel);
    $HudKit::IsTab[%name] = 1;
    $HudKit::PageOf[%name] = %number;
    if (!HudKit::check()) {
        return;
    }
    if ($HudKit::LabelMade[%name] != 1) {
        $HudKit::LabelMade[%name] = 1;
        %h = Obj::get(%panel, "h") - %y;
        if (%h < 10) {
            %h = 10;
        }
        newObject(%name, SimGui::Control, 0, %y, Obj::get(%panel, "w"), %h);
        HudKit::addChild(Obj::get(%panel, "name"), %name);
    }
}

// 1 if this page (a tab's area) is the one showing, or the control is not a page at all
function HudKit::onPage(%panelName, %kid)
{
    %p = $HudKit::PageOf[%kid];
    if (String::len(%p) == 0) {
        return 1;
    }
    if (%p == $HudKit::Cur[%panelName]) {
        return 1;
    }
    return 0;
}

function HudKit::applyPages(%panel)
{
    if (Obj::get(%panel, "collapsed") == 1) {
        return;                             // a minimized panel shows none; expand applies it
    }
    %name = Obj::get(%panel, "name");
    %n = $HudKit::KidCount[%name];
    for (%i = 0; %i < %n; %i++) {
        %kid = $HudKit::Kid[%name @ "_" @ %i];
        Control::SetVisible(%kid, HudKit::onPage(%name, %kid));
    }
}

// ------------------------------------------------------------
// HudLines
// ------------------------------------------------------------
Class::create("HudSlider");

// Obj::named("Key", "HudSlider", %panel, x, y, width, "min max"): a slider with its number shown to
// the right. Drag the knob, or click along it to jump there. In a panel opened with KeyMenu::claimPanel the arrow keys
// work too: up and down pick it, left and right move it by a tenth (HudSlider::setStep to change).
// %panel may be a tab. The range defaults to "0 100". HudSlider::set / get / step / onChange.
// It draws itself (a track, a bar and a knob in the panel's colors) instead of using the game's
// FGSlider. An active FGSlider takes the keyboard: the canvas moves focus to it on the first arrow
// key and then gives it every key. An inactive one is drawn greyed out and ignores the mouse.
// The knob is dragged by an empty HudCtrl on top of it, which the game lets you drag and which
// never takes the keyboard; HudSlider::tick reads where it went.
function HudSlider::init(%this, %panel, %x, %y, %w, %range)
{
    %min = 0;
    %max = 100;
    if (String::len(%range) > 0) {
        %min = getWord(%range, 0);
        %max = getWord(%range, 1);
    }
    %name = Obj::newKey();
    if (String::len(%name) == 0) {
        %name = "HudKitSlider" @ %this;
    }
    %pn = Obj::get(%panel, "name");
    %n = floor(%w / 8);                     // click strips, 8 pixels each
    Obj::set(%this, "name", %name);
    Obj::set(%this, "min", %min);
    Obj::set(%this, "max", %max);
    Obj::set(%this, "x", %x);
    Obj::set(%this, "y", %y);
    Obj::set(%this, "w", %w);
    Obj::set(%this, "n", %n);
    Obj::set(%this, "step", (%max - %min) / 10);
    Obj::set(%this, "whole", floor(%min) == %min && floor(%max) == %max);
    if (HudKit::check() && $HudKit::LabelMade[%name] != 1) {
        $HudKit::LabelMade[%name] = 1;
        %edge = HudKit::edgeColor();
        HudKit::box(%pn, %name @ "T", %x, %y + 6, %w, 6, "0.06 0.06 0.06", %edge);
        HudKit::box(%pn, %name @ "F", %x + 1, %y + 7, 1, 4, %edge, "");
        HudKit::box(%pn, %name @ "K", %x, %y + 1, 7, 16, %edge, "0.9 0.9 0.9");
        for (%k = 0; %k < %n; %k++) {
            %b = newObject(%name @ "C" @ %k, FearGui::FGUniversalButton, %x + floor(%k * %w / %n), %y, floor(%w / %n) + 1, 18);
            HudKit::addChild(%pn, %name @ "C" @ %k);
            %b.active = "True";
            %b.consoleCommand = "HudSlider::clickAt(" @ %this @ ", " @ %k @ ");";
        }
        // the grab handle: an empty HudCtrl over the knob. The game lets you drag a HudCtrl and it
        // never takes the keyboard. Nothing may sit on top of it, or that gets the press instead.
        newObject(%name @ "G", FearGui::HudCtrl, %x - 2, %y, 11, 18);
        HudKit::addChild(%pn, %name @ "G");
    }
    if ($HudKit::SliderIn[%this] != 1) {
        $HudKit::SliderIn[%this] = 1;
        $HudKit::Slider[$HudKit::SliderN + 0] = %this;
        $HudKit::SliderN = $HudKit::SliderN + 1;
    }
    if ($HudKit::SliderTick != 1) {
        $HudKit::SliderTick = 1;
        schedule("HudSlider::tick();", 0.03);
    }
    Obj::set(%this, "text", Obj::named(%name @ "V", "HudLabel", %panel, %x + %w + 6, %y, 50, 16));
    HudKit::keyItem(%panel, %this, "HudSlider::step", "HudSlider::mark");
    HudSlider::set(%this, %min);
}

// set the value (kept between min and max) and show it
function HudSlider::set(%this, %v)
{
    %min = Obj::get(%this, "min");
    %max = Obj::get(%this, "max");
    if (%v < %min) { %v = %min; }
    if (%v > %max) { %v = %max; }
    if (Obj::get(%this, "whole") == 1) { %v = floor(%v + 0.5); }
    Obj::set(%this, "v", %v);
    HudSlider::place(%this);
}

function HudSlider::get(%this)
{
    return Obj::get(%this, "v");
}

function HudSlider::setStep(%this, %step)
{
    Obj::set(%this, "step", %step);
}

// HudSlider::onChange(%s, "MyMod::changed", arg): MyMod::changed(arg, value) runs on every change
function HudSlider::onChange(%this, %fn, %arg)
{
    Obj::set(%this, "fn", %fn);
    Obj::set(%this, "arg", %arg);
}

// move by one step: %dir is 1 or -1
function HudSlider::step(%this, %dir)
{
    HudSlider::set(%this, Obj::get(%this, "v") + %dir * Obj::get(%this, "step"));
    HudSlider::changed(%this);
}

// the bar and the knob where the value says
function HudSlider::place(%this)
{
    %name = Obj::get(%this, "name");
    %min = Obj::get(%this, "min");
    %max = Obj::get(%this, "max");
    %x = Obj::get(%this, "x");
    %y = Obj::get(%this, "y");
    %w = Obj::get(%this, "w");
    %f = 0;
    if (%max != %min) {
        %f = (Obj::get(%this, "v") - %min) / (%max - %min);
    }
    %px = floor(%f * (%w - 7));
    Control::getId(%name @ "F").extent = (%px + 2) @ " 4";
    Control::getId(%name @ "K").position = (%x + %px) @ " " @ (%y + 1);
    if (Obj::get(%this, "drag") != 1) {         // while dragged, the mouse places the handle
        Obj::set(%this, "grab", (%x + %px - 2) @ " " @ %y);
        Control::getId(%name @ "G").position = (%x + %px - 2) @ " " @ %y;
    }
    HudSlider::draw(%this);
}

function HudSlider::draw(%this)
{
    %color = "<f1>";
    if (Obj::get(%this, "mark") == 1) { %color = "<f2>"; }
    HudLabel::setText(Obj::get(%this, "text"), %color @ Obj::get(%this, "v"));
}

// the picked one has its number in the second color
function HudSlider::mark(%this, %on)
{
    Obj::set(%this, "mark", %on);
    HudSlider::draw(%this);
}

// about 30 times a second: a grab handle that was dragged sets its slider
function HudSlider::tick(%gen)
{
    if (%gen != $HudKit::TickGen) {             // HudSlider::rearm has started a newer one
        return;
    }
    // MarmaladeSkies/TangerineTrees patch: a drag needs the mouse cursor, so with it off (play) skip the
    // pass over every slider; it cost ~2 ms a tick with 43 sliders
    if (!isCursorOn(MainWindow)) {
        schedule("HudSlider::tick(" @ $HudKit::TickGen @ ");", 0.03);
        return;
    }
    for (%i = 0; %i < $HudKit::SliderN; %i++) {
        %s = $HudKit::Slider[%i];
        %pos = Control::getPosition(Obj::get(%s, "name") @ "G");
        if (String::len(%pos) > 0 && %pos != Obj::get(%s, "grab")) {
            HudSlider::dragged(%s, %pos);
        }
    }
    schedule("HudSlider::tick(" @ $HudKit::TickGen @ ");", 0.03);
}

// MarmaladeSkies/TangerineTrees patch: leaving a game (EndGame in gui.cs) deletes the game's ConsoleScheduler
// and every scheduled call with it, so in the next game the tick would never run and nothing could be dragged. It
// is started again on every connect and when a hidden panel is shown. The generation number stops a copy that survived.
function HudSlider::rearm()
{
    if ($HudKit::SliderTick != 1) {             // no control needs it yet
        return;
    }
    $HudKit::TickGen++;
    schedule("HudSlider::tick(" @ $HudKit::TickGen @ ");", 0.03);
}

Event::Attach(eventConnected, "HudSlider::rearm();");

// the grab handle is at %pos ("x y"): the value at that spot. The handle is left where the mouse
// put it (moving it back would fight the mouse and judder), except that it is kept on the line.
function HudSlider::dragged(%this, %pos)
{
    %min = Obj::get(%this, "min");
    %max = Obj::get(%this, "max");
    %old = Obj::get(%this, "v");
    %x = Obj::get(%this, "x");
    %y = Obj::get(%this, "y");
    %gx = getWord(%pos, 0);
    if (%gx < %x - 2) { %gx = %x - 2; }
    if (%gx > %x + Obj::get(%this, "w") - 9) { %gx = %x + Obj::get(%this, "w") - 9; }
    if (%gx != getWord(%pos, 0) || getWord(%pos, 1) != %y) {
        Control::getId(Obj::get(%this, "name") @ "G").position = %gx @ " " @ %y;
    }
    Obj::set(%this, "grab", %gx @ " " @ %y);
    Obj::set(%this, "drag", 1);
    HudSlider::set(%this, %min + (%gx + 2 - %x) / (Obj::get(%this, "w") - 7) * (%max - %min));
    Obj::set(%this, "drag", 0);
    HudKit::keyPick(%this);
    if (Obj::get(%this, "v") != %old) {
        HudSlider::changed(%this);
    }
}

// a click on strip %k of %n: the value at the middle of that strip
function HudSlider::clickAt(%this, %k)
{
    %min = Obj::get(%this, "min");
    %max = Obj::get(%this, "max");
    %n = Obj::get(%this, "n");
    %v = %min + (%k + 0.5) / %n * (%max - %min);
    if (%k == 0) { %v = %min; }
    if (%k == %n - 1) { %v = %max; }
    HudSlider::set(%this, %v);
    HudKit::keyPick(%this);
    HudSlider::changed(%this);
}

function HudSlider::changed(%this)
{
    %fn = Obj::get(%this, "fn");
    if (String::len(%fn) > 0) {
        Fn::call(%fn, Obj::get(%this, "arg"), Obj::get(%this, "v"));
    }
}

// ------------------------------------------------------------
// Keys for a panel: anything that can be changed with the arrow keys registers here, in the order
// it was made. HudPanel::arrow(%panel, dir) picks (up, down) and changes (left, right) them.
// ------------------------------------------------------------

// HudKit::keyItem(%panel, %item, "Step::fn", "Mark::fn"): Step::fn(%item, 1 or -1) changes it,
// Mark::fn(%item, 1 or 0) shows whether it is picked. %panel may be a tab.
function HudKit::keyItem(%panel, %item, %stepFn, %markFn)
{
    %in = Obj::get(%panel, "name");
    %top = %panel;
    if ($HudKit::IsTab[%in] == 1) {
        %top = Obj::get(%panel, "panel");
    }
    %tn = Obj::get(%top, "name");
    %n = $HudKit::KeyN[%tn] + 0;
    for (%i = 0; %i < %n; %i++) {
        if ($HudKit::KeyItem[%tn @ "_" @ %i] == %item) {
            return;                         // running the script again adds nothing twice
        }
    }
    $HudKit::KeyItem[%tn @ "_" @ %n] = %item;
    $HudKit::KeyIn[%tn @ "_" @ %n] = %in;
    $HudKit::KeyStep[%tn @ "_" @ %n] = %stepFn;
    $HudKit::KeyMark[%tn @ "_" @ %n] = %markFn;
    $HudKit::KeyTop[%item] = %tn;
    $HudKit::KeyN[%tn] = %n + 1;
}

// make %item the picked one of its panel (a click on it does this)
function HudKit::keyPick(%item)
{
    %tn = $HudKit::KeyTop[%item];
    for (%i = 0; %i < $HudKit::KeyN[%tn]; %i++) {
        if ($HudKit::KeyItem[%tn @ "_" @ %i] == %item) {
            HudKit::keyMarkAt(%tn, %i);
        }
    }
}

function HudKit::keyMarkAt(%tn, %i)
{
    %old = $HudKit::KeyPick[%tn];
    if (String::len(%old) > 0 && %old != %i) {
        Fn::call($HudKit::KeyMark[%tn @ "_" @ %old], $HudKit::KeyItem[%tn @ "_" @ %old], 0);
    }
    $HudKit::KeyPick[%tn] = %i;
    Fn::call($HudKit::KeyMark[%tn @ "_" @ %i], $HudKit::KeyItem[%tn @ "_" @ %i], 1);
}

// is item %i on the page (tab) that is showing?
function HudKit::keyShown(%tn, %i)
{
    return HudKit::onPage(%tn, $HudKit::KeyIn[%tn @ "_" @ %i]);
}

// the arrow keys for a panel: up and down pick, left and right change. "" just marks the first.
function HudPanel::arrow(%panel, %dir)
{
    %tn = Obj::get(%panel, "name");
    %n = $HudKit::KeyN[%tn] + 0;
    if (%n == 0) {
        return;
    }
    %at = $HudKit::KeyPick[%tn];
    if (String::len(%at) == 0 || !HudKit::keyShown(%tn, %at)) {
        // nothing picked on this tab yet: start at its first item
        for (%i = %n - 1; %i >= 0; %i--) {
            if (HudKit::keyShown(%tn, %i)) { %first = %i; }
        }
        if (String::len(%first) == 0) {
            return;
        }
        HudKit::keyMarkAt(%tn, %first);
        if (%dir == "up" || %dir == "down" || %dir == "") {
            return;
        }
        %at = %first;
    }
    if (%dir == "up" || %dir == "down") {
        %by = 1;
        if (%dir == "up") { %by = -1; }
        %i = %at;
        for (%k = 0; %k < %n; %k++) {
            %i = (%i + %by + %n) % %n;
            if (HudKit::keyShown(%tn, %i)) {
                HudKit::keyMarkAt(%tn, %i);
                return;
            }
        }
        return;
    }
    if (%dir == "left") {
        Fn::call($HudKit::KeyStep[%tn @ "_" @ %at], $HudKit::KeyItem[%tn @ "_" @ %at], -1);
    }
    if (%dir == "right") {
        Fn::call($HudKit::KeyStep[%tn @ "_" @ %at], $HudKit::KeyItem[%tn @ "_" @ %at], 1);
    }
}

Class::create("HudLines");

// Obj::new("HudLines", panel, x, y, width, lineCount)
// Newest line at the bottom. Line height comes from $HudKit::lineHeight.
function HudLines::init(%this, %panel, %x, %y, %w, %count)
{
    %key = Obj::newKey();                   // read first: the labels below use keys too
    if (String::len(%key) == 0) {
        %key = "HudKitLines" @ %this;
    }
    Obj::set(%this, "count", %count);
    %lh = $HudKit::lineHeight;
    for (%i = 0; %i < %count; %i++) {
        %ly = %y + (%i * %lh);
        %label = Obj::named(%key @ "L" @ %i, "HudLabel", %panel, %x, %ly, %w, %lh);
        Obj::set(%this, "label" @ %i, %label);
        Obj::set(%this, "text" @ %i, "");
    }
}

// add a line at the bottom; older lines move up
function HudLines::push(%this, %text)
{
    %n = Obj::get(%this, "count");
    for (%i = 0; %i < %n - 1; %i++) {
        %next = %i + 1;
        Obj::set(%this, "text" @ %i, Obj::get(%this, "text" @ %next));
    }
    %last = %n - 1;
    Obj::set(%this, "text" @ %last, %text);
    HudLines::redraw(%this);
}

// add a line that disappears after %seconds
function HudLines::pushFading(%this, %text, %seconds)
{
    HudLines::push(%this, %text);
    // Schedule::Add drops an earlier call with the same text, so every line gets its own tag
    $HudLines::Seq++;
    Schedule::Add("HudLines::expire(" @ %this @ ");", %seconds, "HudLines" @ $HudLines::Seq);
}

// remove the oldest line still showing
function HudLines::expire(%this)
{
    if (Str::isEmpty(Obj::className(%this))) {
        return;
    }
    %n = Obj::get(%this, "count");
    for (%i = 0; %i < %n; %i++) {
        if (!Str::isEmpty(Obj::get(%this, "text" @ %i))) {
            Obj::set(%this, "text" @ %i, "");
            HudLines::redraw(%this);
            return;
        }
    }
}

function HudLines::clear(%this)
{
    %n = Obj::get(%this, "count");
    for (%i = 0; %i < %n; %i++) {
        Obj::set(%this, "text" @ %i, "");
    }
    HudLines::redraw(%this);
}

function HudLines::redraw(%this)
{
    %n = Obj::get(%this, "count");
    for (%i = 0; %i < %n; %i++) {
        %label = Obj::get(%this, "label" @ %i);
        HudLabel::setText(%label, Obj::get(%this, "text" @ %i));
    }
}

function HudLines::onDestroy(%this)
{
    HudLines::clear(%this);
}

// ------------------------------------------------------------
// HudBox: a panel with one block of text in it
// ------------------------------------------------------------
Class::create("HudBox");

// Obj::named("MyHud", "HudBox", x, y, width, height, shaded)
// shaded is 2 (the framed look: outline, title, - and x) unless you pass 1 (a plain dark
// box) or 0 (no background). Width and height are the size of the whole window; the text
// area is inside the frame, 28 pixels down and 14 in from each side. Framed boxes need a
// width of at least 150. The title starts as the key; change it with HudBox::setTitle.
// The GUI objects are named after the key: MyHudPanel and MyHudText.
function HudBox::init(%this, %x, %y, %w, %h, %shaded)
{
    %key = Obj::newKey();                   // read first: the objects below use keys too
    if (String::len(%key) == 0) {
        %key = "HudKitBox" @ %this;
    }
    if (String::len(%shaded) == 0) {
        %shaded = 2;
    }
    %panel = Obj::named(%key @ "Panel", "HudPanel", %x, %y, %w, %h, %shaded);
    if (%shaded == 2) {
        HudPanel::setTitle(%panel, %key);
        %label = Obj::named(%key @ "Text", "HudLabel", %panel, 14, 28, %w - 28, %h - 42);
    }
    else {
        %label = Obj::named(%key @ "Text", "HudLabel", %panel, 4, 3, %w - 8, %h - 6);
    }
    Obj::set(%this, "panel", %panel);
    Obj::set(%this, "label", %label);
}

// the text on the title tab (framed boxes only)
function HudBox::setTitle(%this, %title)
{
    HudPanel::setTitle(Obj::get(%this, "panel"), %title);
}

function HudBox::setText(%this, %text)
{
    HudLabel::setText(Obj::get(%this, "label"), %text);
}

function HudBox::getText(%this)
{
    return HudLabel::getText(Obj::get(%this, "label"));
}

function HudBox::clear(%this)
{
    HudLabel::clear(Obj::get(%this, "label"));
}

function HudBox::show(%this)
{
    HudPanel::expand(Obj::get(%this, "panel"));      // a minimized box comes back open
    HudPanel::show(Obj::get(%this, "panel"));
}

function HudBox::hide(%this)
{
    HudPanel::hide(Obj::get(%this, "panel"));
}

// Add the box to the play screen right now. A box already does this when it is
// created, so you rarely need it. Safe to call any time.
function HudBox::attach(%this)
{
    HudPanel::attach(Obj::get(%this, "panel"));
}

function HudBox::onDestroy(%this)
{
    Obj::destroy(Obj::get(%this, "label"));
    Obj::destroy(Obj::get(%this, "panel"));
}
