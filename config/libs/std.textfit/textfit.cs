// textfit.cs  -  measure text and make it fit a width in pixels.
//
//   import("std.textfit");
//
//   Text::width("Ana");                          how wide it is, in pixels
//   Text::fit("[TR] VeryLongPlayerName", 90);    "[TR] VeryLongPl..." (cut so it fits 90 pixels)
//   Text::fit("[TR] VeryLongPlayerName", 90, "~");   use your own ending
//   Text::wrap("a long sentence to show", 140);  line breaks added so no line is wider than 140
//   Text::setFont("sf_orange214_10.pft");        which font to measure with
//
// It measures with Font::getStringPixelWidth, the same call StatHUD uses, and
// starts with the font StatHUD uses (Text::font() tells you which is in use). Use the plain text: fit and
// wrap BEFORE you add color tags or HudText::escape, because tags have no
// width of their own and would be counted.
//
// Text::wrap never breaks a word, so a single word wider than the width gets a
// line to itself.

function Text::setFont(%font)
{
    $Text::Font = %font;
}

// the font in use: the one you set, or the one StatHUD uses
function Text::font()
{
    if (String::len($Text::Font) == 0) {
        return "sf_orange214_10.pft";
    }
    return $Text::Font;
}

function Text::width(%text)
{
    return Font::getStringPixelWidth(Text::font(), %text);
}

// Cut the text so that it plus the ending is no wider than %pixels.
// Text that already fits is returned unchanged.
function Text::fit(%text, %pixels, %ending)
{
    if (Text::width(%text) <= %pixels) {
        return %text;
    }
    if (String::len(%ending) == 0) {
        %ending = "...";
    }
    if (Text::width(%ending) > %pixels) {
        return "";
    }
    // find the most characters that still fit (binary search)
    %lo = 0;
    %hi = String::len(%text);
    while (%lo < %hi) {
        %mid = floor((%lo + %hi + 1) / 2);
        if (Text::width(String::getSubStr(%text, 0, %mid) @ %ending) <= %pixels) {
            %lo = %mid;
        }
        else {
            %hi = %mid - 1;
        }
    }
    return String::getSubStr(%text, 0, %lo) @ %ending;
}

// Add line breaks so no line is wider than %pixels (a word is never split).
function Text::wrap(%text, %pixels)
{
    %n = Str::wordCount(%text);
    %out = "";
    %line = "";
    for (%i = 0; %i < %n; %i++) {
        %word = getWord(%text, %i);
        if (String::len(%line) == 0) {
            %try = %word;
        }
        else {
            %try = %line @ " " @ %word;
        }
        if (String::len(%line) > 0 && Text::width(%try) > %pixels) {
            if (String::len(%out) == 0) {
                %out = %line;
            }
            else {
                %out = %out @ "\n" @ %line;
            }
            %line = %word;
        }
        else {
            %line = %try;
        }
    }
    if (String::len(%line) > 0) {
        if (String::len(%out) == 0) {
            %out = %line;
        }
        else {
            %out = %out @ "\n" @ %line;
        }
    }
    return %out;
}
