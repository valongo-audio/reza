#include "check.h"

#include "ValongoJucePaths.h"

// The text/uri-list entry of a file dragged out of the window on Linux. The encoder is pure, so it is tested on every system.

TEST (externaldrag_encodes_the_path_and_ends_with_crlf)
{
    const auto entry = valongo::encodeFileUriListEntry ("/tmp/Trado-export/1a2b/Prueba release - 01 Intro (2b).mid");
    CHECK (entry == "file:///tmp/Trado-export/1a2b/Prueba%20release%20-%2001%20Intro%20%282b%29.mid\r\n");
    CHECK (entry.matchesWildcard ("?*://*", false)); // XWindowSystem::externalDragFileInit then leaves it as it is
}

TEST (externaldrag_escapes_reserved_and_utf8_bytes)
{
    const auto entry = valongo::encodeFileUriListEntry (juce::String::fromUTF8 ("/tmp/100% #1?/Canci\xc3\xb3n \xc3\xb1.mid"));
    CHECK (entry == "file:///tmp/100%25%20%231%3F/Canci%C3%B3n%20%C3%B1.mid\r\n");
    CHECK (entry.matchesWildcard ("?*://*", false));
    CHECK (valongo::encodeFileUriListEntry ("/a-b._~/C9.wav") == "file:///a-b._~/C9.wav\r\n");
}

#if ! JUCE_LINUX
TEST (externaldrag_leaves_the_path_as_it_is_off_linux)
{
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("a b (1).mid");
    CHECK (valongo::externalDragFileEntry (file) == file.getFullPathName());
}
#endif

TEST (urilist_parses_crlf_lf_comments_schemes_and_percent_encoding)
{
    const juce::String payload =
        "# comment line\r\n"
        "\r\n"
        "file:///tmp/Trado-export/test/Prueba%20release%20-%2001%20Intro%20%282b%29.mid\r\n"
        "http://example.com/ignored.mid\r\n"
        "file://remote-host/share/ignored.wav\r\n"
        "FILE://localhost/tmp/a+b%20c%231%3F.wav\n"
        "file:///tmp/Canci%C3%B3n%20%C3%B1.casalsong\r\n"
        "file:///tmp/bad%00null.wav\r\n";

    const auto parsed = valongo::parseFileUriList (payload);
    CHECK (parsed.size() == 3);
    CHECK (parsed[0] == "/tmp/Trado-export/test/Prueba release - 01 Intro (2b).mid");
    CHECK (parsed[1] == "/tmp/a+b c#1?.wav");
    CHECK (parsed[2] == juce::String::fromUTF8 ("/tmp/Canci\xc3\xb3n \xc3\xb1.casalsong"));
}

TEST (urilist_roundtrips_encoded_entries)
{
    const juce::String original = juce::String::fromUTF8 ("/tmp/100% #1? (2b)/Canci\xc3\xb3n + \xc3\xb1.mid");
    const auto encoded = valongo::encodeFileUriListEntry (original);
    const auto parsed = valongo::parseFileUriList (encoded);
    CHECK (parsed.size() == 1);
    CHECK (parsed[0] == original);
}
