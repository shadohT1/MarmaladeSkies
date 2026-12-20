// lib.cs  -  the import system for Tribes 1 script.
//
// Put this file in  config\libs\  and run it once, early (autoexec.cs):
//     exec("libs\\lib.cs");
//
// A library is either
//     libs\<name>\library.cs     a folder with a manifest, or
//     libs\<name>.cs             one plain file
//
// Using one:
//     import("std.list");
//
// A manifest is ordinary script that runs top to bottom, so anything it
// requires is loaded first:
//     Library::declare("hud.widgets", "1.2.0");
//     Library::requires("std.list", "1.0");
//     Library::provides("Panel Label");
//     Library::files("panel.cs label.cs");
//
// Rules:
//   * every library loads once, however many mods import it
//   * there is one copy of each library name (T1 has one global function
//     space, so two versions cannot load side by side)
//   * version checks are: same major number, and at least the minor wanted
//   * file names in Library::files must not contain spaces

// ------------------------------------------------------------
// Paths
// ------------------------------------------------------------
// exec paths are relative to the config folder; isFile needs "config\\" added.
// Libraries can also live inside a zip mounted with newObject(Name, SimVolume, "x.zip")
// (see tools\package.ps1). Files inside a mounted zip are not seen by isFile, are found
// by File::findFirst, and only run with forward slashes in the path, so paths are
// converted to forward slashes before exec and before the search.

$Lib::Verbose = 0;

// "libs\std.list\list.cs" -> "libs/std.list/list.cs"
function Lib::slashes(%s)
{
    %out = "";
    %n = String::len(%s);
    for (%i = 0; %i < %n; %i++) {
        %c = String::getSubStr(%s, %i, 1);
        if (%c == "\\") {
            %c = "/";
        }
        %out = %out @ %c;
    }
    return %out;
}

function Lib::fileExists(%rel)
{
    if (isFile("config\\" @ %rel)) {
        return 1;
    }
    // inside a mounted zip
    %f = Lib::slashes(%rel);
    if (File::findFirst(%f) == %f) {
        return 1;
    }
    return 0;
}

function Lib::run(%rel)
{
    if ($Lib::Verbose == 1) {
        echo("import: running " @ %rel);
    }
    exec(Lib::slashes(%rel));
}

// Library::path("mods\\mymod\\libs");   adds another folder to search
function Library::path(%dir)
{
    if (String::len($Lib::PathNum) == 0) {
        $Lib::PathNum = 0;
    }
    %last = String::getSubStr(%dir, String::len(%dir) - 1, 1);
    if (%last != "\\") {
        %dir = %dir @ "\\";
    }
    $Lib::PathDir[$Lib::PathNum] = %dir;
    $Lib::PathNum++;
}

// ------------------------------------------------------------
// Small helpers (this file does not depend on any other library)
// ------------------------------------------------------------

// number of space-separated words.
// getWord() returns -1 (not "") past the end on Tribes 1.40, so words are
// counted by looking for spaces instead.
function Lib::wordCount(%s)
{
    %n = 0;
    while (String::len(%s) > 0 && %n < 256) {
        %sp = String::findSubStr(%s, " ");
        if (%sp < 0) {
            %n++;
            return %n;
        }
        if (%sp > 0) {
            %n++;
        }
        %s = String::getSubStr(%s, %sp + 1, 9999);
    }
    return %n;
}

// the %n-th number in a version like "1.2.3" (0-based); 0 if missing
function Ver::part(%v, %n)
{
    for (%i = 0; %i < %n; %i++) {
        %dot = String::findSubStr(%v, ".");
        if (%dot < 0) {
            return 0;
        }
        %v = String::getSubStr(%v, %dot + 1, 99);
    }
    %dot = String::findSubStr(%v, ".");
    if (%dot >= 0) {
        %v = String::getSubStr(%v, 0, %dot);
    }
    if (String::len(%v) == 0) {
        return 0;
    }
    return %v + 0;
}

// is the version we have good enough for the version wanted?
function Ver::compatible(%have, %want)
{
    if (Ver::part(%have, 0) != Ver::part(%want, 0)) {
        return 0;
    }
    return Ver::part(%have, 1) >= Ver::part(%want, 1);
}

// ------------------------------------------------------------
// Finding a library
// ------------------------------------------------------------
// Sets $Lib::FoundKind ("folder" or "file"), $Lib::FoundDir, $Lib::FoundFile.
function Lib::find(%name)
{
    if ($Lib::Verbose == 1) {
        echo("import: looking for '" @ %name @ "' in " @ $Lib::PathNum @ " folder(s)");
    }
    for (%i = 0; %i < $Lib::PathNum; %i++) {
        %root = $Lib::PathDir[%i];
        if ($Lib::Verbose == 1) {
            echo("import:   root " @ %i @ " = '" @ %root @ "'");
        }

        %folder = %root @ %name @ "\\";
        if (Lib::fileExists(%folder @ "library.cs")) {
            $Lib::FoundKind = "folder";
            $Lib::FoundDir  = %folder;
            $Lib::FoundFile = "";
            return 1;
        }

        %file = %root @ %name @ ".cs";
        if (Lib::fileExists(%file)) {
            $Lib::FoundKind = "file";
            $Lib::FoundDir  = %root;
            $Lib::FoundFile = %file;
            return 1;
        }
    }
    return 0;
}

// ------------------------------------------------------------
// import
// ------------------------------------------------------------
function Library::import(%name)
{
    if ($Lib::Loaded[%name] == 1) {
        return 1;
    }
    if ($Lib::Loading[%name] == 1) {
        echo("import: circular import of '" @ %name @ "'");
        return 0;
    }
    if (!Lib::find(%name)) {
        echo("import: library '" @ %name @ "' not found. Looked for:");
        for (%i = 0; %i < $Lib::PathNum; %i++) {
            echo("    config\\" @ $Lib::PathDir[%i] @ %name @ "\\library.cs");
            echo("    config\\" @ $Lib::PathDir[%i] @ %name @ ".cs");
        }
        return 0;
    }

    // copy these now: loading dependencies will call Lib::find again
    %kind = $Lib::FoundKind;
    %dir  = $Lib::FoundDir;
    %file = $Lib::FoundFile;

    $Lib::Loading[%name] = 1;
    $Lib::Bad[%name] = "";
    $Lib::Dir[%name] = %dir;

    %prev = $Lib::Current;
    $Lib::Current = %name;

    if (%kind == "folder") {
        Lib::run(%dir @ "library.cs");
    }
    else {
        Lib::run(%file);
    }

    $Lib::Current = %prev;
    $Lib::Loading[%name] = "";

    if ($Lib::Bad[%name] == 1) {
        echo("import: '" @ %name @ "' could not be loaded");
        return 0;
    }

    $Lib::Loaded[%name] = 1;
    if ($Lib::Seen[%name] != 1) {
        $Lib::Seen[%name] = 1;
        $Lib::Names = $Lib::Names @ " " @ %name;
    }
    return 1;
}

// short form, so mods read like  import("std.list");
function import(%name)
{
    return Library::import(%name);
}

// run a library's files again (after editing it). Its dependencies stay loaded.
function Library::reload(%name)
{
    $Lib::Loaded[%name] = "";
    return Library::import(%name);
}

// ------------------------------------------------------------
// Manifest commands (call these from a library's library.cs)
// ------------------------------------------------------------

function Library::declare(%name, %version)
{
    if (%name != $Lib::Current) {
        echo("import: library.cs for '" @ $Lib::Current @ "' declares itself as '" @ %name @ "'");
    }
    $Lib::Version[%name] = %version;
}

// Library::requires("std.list", "1.0");   version is optional
function Library::requires(%dep, %want)
{
    %me = $Lib::Current;

    if (!Library::import(%dep)) {
        echo("import: '" @ %me @ "' needs '" @ %dep @ "', which could not be loaded");
        $Lib::Bad[%me] = 1;
        return 0;
    }
    if (String::len(%want) > 0 && !Ver::compatible($Lib::Version[%dep], %want)) {
        echo("import: '" @ %me @ "' wants " @ %dep @ " " @ %want @ " but " @ $Lib::Version[%dep] @ " is loaded");
        $Lib::Bad[%me] = 1;
        return 0;
    }
    return 1;
}

// Library::provides("Panel Label");
// Registers the namespaces a library defines and warns if another library
// already owns one. This is how name clashes get caught early.
function Library::provides(%list)
{
    %me = $Lib::Current;
    %n = Lib::wordCount(%list);
    for (%i = 0; %i < %n; %i++) {
        %ns = getWord(%list, %i);
        %owner = $Lib::Owner[%ns];
        if (String::len(%owner) > 0 && %owner != %me) {
            echo("import: WARNING '" @ %me @ "' and '" @ %owner @ "' both define " @ %ns @ "::");
        }
        else {
            $Lib::Owner[%ns] = %me;
        }
    }
}

// Library::files("panel.cs label.cs");   names are relative to the library folder
function Library::files(%list)
{
    %me = $Lib::Current;
    if ($Lib::Bad[%me] == 1) {
        return 0;
    }
    %n = Lib::wordCount(%list);
    for (%i = 0; %i < %n; %i++) {
        Lib::run($Lib::Dir[%me] @ getWord(%list, %i));
    }
    return 1;
}

// ------------------------------------------------------------
// Information
// ------------------------------------------------------------

function Library::isLoaded(%name)
{
    return $Lib::Loaded[%name] == 1;
}

function Library::version(%name)
{
    return $Lib::Version[%name];
}

function Library::list()
{
    %n = Lib::wordCount($Lib::Names);
    echo("Loaded libraries (" @ %n @ "):");
    for (%i = 0; %i < %n; %i++) {
        %name = getWord($Lib::Names, %i);
        %v = $Lib::Version[%name];
        if (String::len(%v) == 0) {
            %v = "(no version)";
        }
        echo("  " @ %name @ "  " @ %v);
    }
}

// ------------------------------------------------------------
// Start-up (safe to exec this file again)
// ------------------------------------------------------------
function Lib::init()
{
    if ($Lib::Init == 1) {
        return;
    }
    $Lib::Init = 1;
    $Lib::PathNum = 0;
    Library::path("libs\\");
}

Lib::init();
