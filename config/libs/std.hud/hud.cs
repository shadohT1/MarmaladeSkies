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
    Control::SetVisible(Obj::get(%this, "name"), true);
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
        %color = $HudKit::FrameColor;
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
        newObject(%text, FearGuiFormattedText, 30, 3, %tw - 8, 16);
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
        newObject(%name @ "CloseX", FearGuiFormattedText, %cx + 8, 3, 12, 16);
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
    %x.extent = (%tw - 8) @ " 16";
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
        Control::SetVisible($HudKit::Kid[%name @ "_" @ %i], %open == 1);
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

// Add a child (a label) to a panel. A panel that is on the play screen is found by
// its full path (playGui\Name), the way FlappyBird adds to its container; one that
// is not yet on the screen is found by its plain name.
function HudKit::addChild(%panelName, %child)
{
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
// HudLines
// ------------------------------------------------------------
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
