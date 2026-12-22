// Unit tests for the tagging engine. Files are generated in AT_TEST_TMP.
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "actions.hpp"
#include "convert.hpp"
#include "cover.hpp"
#include "demo.hpp"
#include "exporter.hpp"
#include "filter.hpp"
#include "playlist.hpp"
#include "replaygain.hpp"
#include "script.hpp"
#include "settings.hpp"
#include "tagsources.hpp"
#include "textutil.hpp"
#include "track.hpp"

using namespace at;

static int gFail = 0, gPass = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (cond)                                                                   \
            gPass++;                                                                \
        else {                                                                      \
            gFail++;                                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                           \
    } while (0)

#define CHECK_EQ(a, b)                                                                                     \
    do {                                                                                                   \
        auto _va = (a);                                                                                    \
        auto _vb = (b);                                                                                    \
        if (_va == _vb)                                                                                    \
            gPass++;                                                                                       \
        else {                                                                                             \
            gFail++;                                                                                       \
            std::printf("FAIL %s:%d: %s == %s\n   got: [%s]\n  want: [%s]\n", __FILE__, __LINE__, #a, #b, \
                        std::string(_va).c_str(), std::string(_vb).c_str());                              \
        }                                                                                                  \
    } while (0)

static std::string tmp(const std::string& name) { return std::string(AT_TEST_TMP) + "/" + name; }

static Track sampleTrack() {
    Track t;
    t.path = "/music/Artist/Album/03 - Some Title.mp3";
    t.fields.set("TITLE", "some title (live)");
    t.fields.set("ARTIST", "The Band");
    t.fields.set("ALBUM", "Greatest Hits");
    t.fields.set("TRACK", "3/12");
    t.fields.set("YEAR", "1999");
    t.fields.setValues("GENRE", {"Rock", "Pop"});
    t.info.bitrate = 320;
    t.info.length = 245.4;
    t.info.codec = "MPEG-1 Layer 3";
    return t;
}

static std::string ev(const std::string& s, const Track* t = nullptr) {
    ScriptEnv e;
    e.track = t;
    e.counter = 5;
    return evalScript(s, e);
}

static void testText() {
    CHECK_EQ(toUpper("straße"), std::string("STRASSE"));
    CHECK_EQ(capsMixed("hello wORLD (live at the BBC)"), std::string("Hello World (Live At The Bbc)"));
    CHECK_EQ(capsSentence("HELLO world. again"), std::string("Hello world. again"));
    CHECK_EQ(capsFirst("hello wORLD"), std::string("Hello WORLD"));
    CHECK(naturalCompare("Track 2", "Track 10") < 0);
    CHECK(naturalCompare("b", "A") > 0);
    CHECK_EQ(std::to_string(leadingInt("03/12")), std::string("3"));
    CHECK_EQ(relativePath("/a/b/c/d.mp3", "/a/b"), std::string("c/d.mp3"));
    CHECK_EQ(relativePath("/a/x/d.mp3", "/a/b"), std::string("../x/d.mp3"));
    CHECK_EQ(u8substr("äöü", 1, 1), std::string("ö"));
    uint32_t c = crc32("123456789", 9);
    CHECK(c == 0xCBF43926u);
}

static void testScript() {
    Track t = sampleTrack();
    CHECK_EQ(ev("%artist% - %title%", &t), std::string("The Band - some title (live)"));
    CHECK_EQ(ev("$num(%track%,2)", &t), std::string("03"));
    CHECK_EQ(ev("$if(%album%,yes,no)", &t), std::string("yes"));
    CHECK_EQ(ev("$if(%comment%,yes,no)", &t), std::string("no"));
    CHECK_EQ(ev("$if2(%comment%,%year%)", &t), std::string("1999"));
    CHECK_EQ(ev("$if($eql(%year%,1999),old,new)", &t), std::string("old"));
    CHECK_EQ(ev("$ifgreater(%_bitrate%,256,high,low)", &t), std::string("high"));
    CHECK_EQ(ev("$caps(%title%)", &t), std::string("Some Title (Live)"));
    CHECK_EQ(ev("$upper($left(%artist%,3))", &t), std::string("THE"));
    CHECK_EQ(ev("$right(%album%,4)", &t), std::string("Hits"));
    CHECK_EQ(ev("$mid(%album%,2,3)", &t), std::string("rea"));
    CHECK_EQ(ev("$replace(%title%,live,studio, ,_)", &t), std::string("some_title_(studio)"));
    CHECK_EQ(ev("$regexp(%title%,'\\s*\\(.*\\)',)", &t), std::string("some title"));
    CHECK_EQ(ev("$regexp(%artist%,^The (.*)$,'$1, The')", &t), std::string("Band, The"));
    CHECK_EQ(ev("$len(%album%)", &t), std::string("13"));
    CHECK_EQ(ev("$regexp(Rope And Anchor,(And)(?!$),<$1>)"), std::string("Rope <And> Anchor"));  // GRegex JIT bug
    CHECK_EQ(ev("%genre%", &t), std::string("Rock\\\\Pop"));
    CHECK_EQ(ev("$meta(genre)", &t), std::string("Rock, Pop"));
    CHECK_EQ(ev("$meta(genre,2)", &t), std::string("Pop"));
    CHECK_EQ(ev("$meta_sep(genre,' / ')", &t), std::string("Rock / Pop"));
    CHECK_EQ(ev("%_filename%", &t), std::string("03 - Some Title"));
    CHECK_EQ(ev("%_extension%|%_directory%|%_parent_directory%", &t), std::string("mp3|Album|Artist"));
    CHECK_EQ(ev("%_length%", &t), std::string("4:05"));
    CHECK_EQ(ev("%_counter%", &t), std::string("5"));
    CHECK_EQ(ev("'%title%' is literal, '' quote", &t), std::string("%title% is literal, ' quote"));
    CHECK_EQ(ev("(a, b)"), std::string("(a, b)"));
    CHECK_EQ(ev("$add(1,2,3) $sub(10,4) $mul(3,4) $div(9,2) $mod(9,4)"), std::string("6 6 12 4 1"));
    CHECK_EQ(ev("$trim(  x  )"), std::string("x"));
    CHECK_EQ(ev("$strstr(abcabc,c) $strrstr(abcabc,c)"), std::string("3 6"));
    CHECK_EQ(ev("$cutLeft(abcdef,2)$cutRight(abcdef,2)"), std::string("cdefabcd"));
    CHECK_EQ(ev("$repeat(ab,3)"), std::string("ababab"));
    CHECK_EQ(ev("$validate(a:b?c,_)"), std::string("a_b_c"));
    CHECK_EQ(ev("$puts(x,42)value=$get(x)"), std::string("value="));  // no variable storage without env.vars
    CHECK_EQ(ev("$unknownfn(a)"), std::string("$unknownfn(a)"));
    CHECK_EQ(ev("$directory(/a/b/c/file.mp3,2)"), std::string("b"));
    CHECK_EQ(ev("100%"), std::string("100%"));
    CHECK_EQ(ev("$fmtnum(1234567)"), std::string("1,234,567"));
    std::string f;
    CHECK(Script("%title%").isPlainField(f) && f == "TITLE");
    CHECK(!Script("$upper(%title%)").isPlainField(f));
}

static void testFilter() {
    Track t = sampleTrack();
    CHECK(Filter("artist HAS band").matches(t));
    CHECK(!Filter("artist IS band").matches(t));
    CHECK(Filter("artist IS \"the band\"").matches(t));
    CHECK(Filter("comment MISSING").matches(t));
    CHECK(Filter("title PRESENT AND year EQUAL 1999").matches(t));
    CHECK(Filter("%_bitrate% GREATER 256").matches(t));
    CHECK(!Filter("%_bitrate% LESS 256").matches(t));
    CHECK(Filter("genre IS pop").matches(t));  // any value of a multi-value field
    CHECK(Filter("NOT album HAS live").matches(t));
    CHECK(Filter("(artist HAS xyz OR album HAS greatest) AND year GREATER 1990").matches(t));
    CHECK(Filter("title MATCHES \"\\(live\\)$\"").matches(t));
    CHECK(Filter("\"$len(%album%)\" GREATER 10").matches(t));
    CHECK(Filter("greatest").matches(t));
    CHECK(!Filter("nonexistent").matches(t));
    CHECK(!Filter("artist HAS").valid());
}

static void testGuess() {
    auto g = compileGuess("%artist% - %title%");
    std::vector<std::pair<std::string, std::string>> v;
    CHECK(guessValues(g, "A - B - C", v));
    CHECK(v.size() == 2 && v[0].second == "A" && v[1].second == "B - C");
    g = compileGuess("%artist%\\%album%\\%track%. %title%");
    CHECK(g.separators == 2);
    std::string src = guessSource("/m/Some Artist/Some Album/07. Song.mp3", g.separators);
    CHECK_EQ(src, std::string("Some Artist/Some Album/07. Song"));
    CHECK(guessValues(g, src, v));
    CHECK(v.size() == 4 && v[0].second == "Some Artist" && v[2].second == "07" && v[3].second == "Song");
    g = compileGuess("%track% %dummy% - %title%");
    CHECK(guessValues(g, "01 xx - yy", v) && v.size() == 2 && v[1].second == "yy");
    CHECK(!compileGuess("no fields").ok);

    std::string nn;
    CHECK(filenameToFilename("Artist - Title", "%1 - %2", "%2 (%1)", nn));
    CHECK_EQ(nn, std::string("Title (Artist)"));

    Track t = sampleTrack();
    RenameOptions ro;
    CHECK_EQ(formatFilename(t, "$num(%track%,2) - %title%", ro), std::string("/music/Artist/Album/03 - some title (live).mp3"));
    CHECK_EQ(formatFilename(t, "%artist%\\%album%\\%title%", ro), std::string("/music/Artist/Album/The Band/Greatest Hits/some title (live).mp3"));
    CHECK_EQ(formatFilename(t, "/out/%album%/%title%", ro), std::string("/out/Greatest Hits/some title (live).mp3"));
    CHECK_EQ(formatFilename(t, "..\\..\\%album%\\%title%", ro), std::string("/music/Greatest Hits/some title (live).mp3"));
    // An empty leading field must not turn the name into a path below /.
    CHECK_EQ(formatFilename(t, "%albumartist%/%album%/%title%", ro), std::string("/music/Artist/Album/Greatest Hits/some title (live).mp3"));
    t.fields.set("TITLE", "AC/DC: live");
    CHECK_EQ(formatFilename(t, "%title%", ro), std::string("/music/Artist/Album/AC-DC: live.mp3"));
    ro.windowsSafe = true;
    CHECK_EQ(formatFilename(t, "%title%", ro), std::string("/music/Artist/Album/AC-DC - live.mp3"));

    std::vector<Track> ts(3, sampleTrack());
    std::vector<Track*> tp;
    for (auto& x : ts) tp.push_back(&x);
    std::string err;
    CHECK(textToTags(tp, {"1. One", "", "2. Two", "3. Three"}, "%track%. %title%", err) == 3);
    CHECK_EQ(ts[2].fields.get("TITLE"), std::string("Three"));

    ts[0].path = "/a/x/1.mp3";
    ts[1].path = "/a/x/2.mp3";
    ts[2].path = "/a/y/1.mp3";
    NumberingOptions no;
    no.leadingZeros = true;
    no.saveTotal = true;
    no.setDisc = true;
    autoNumber(tp, no);
    CHECK_EQ(ts[1].fields.get("TRACK"), std::string("02/02"));
    CHECK_EQ(ts[2].fields.get("TRACK"), std::string("01/01"));
    CHECK_EQ(ts[2].fields.get("DISCNUMBER"), std::string("2"));
}

static void testActions() {
    Track t = sampleTrack();
    ActionContext ctx;
    Action a;
    a.type = ActionType::Replace;
    a.field = "TITLE";
    a.p1 = "LIVE";
    a.p2 = "Studio";
    CHECK(applyAction(a, t, ctx));
    CHECK_EQ(t.fields.get("TITLE"), std::string("some title (Studio)"));
    a.p1 = "tit";
    a.p2 = "X";
    a.wholeWord = true;
    CHECK(!applyAction(a, t, ctx));
    a.p1 = "title";
    CHECK(applyAction(a, t, ctx));
    CHECK_EQ(t.fields.get("TITLE"), std::string("some X (Studio)"));

    Action c;
    c.type = ActionType::CaseConversion;
    c.field = "_ALL";
    c.mode = int(CaseMode::Mixed);
    applyAction(c, t, ctx);
    CHECK_EQ(t.fields.get("TITLE"), std::string("Some X (Studio)"));

    Action r;
    r.type = ActionType::ReplaceRegex;
    r.field = "ARTIST";
    r.p1 = "^the (.*)$";
    r.p2 = "$1, The";
    CHECK(applyAction(r, t, ctx));
    CHECK_EQ(t.fields.get("ARTIST"), std::string("Band, The"));

    Action f;
    f.type = ActionType::FormatValue;
    f.field = "ALBUMARTIST";
    f.p1 = "%artist%";
    CHECK(applyAction(f, t, ctx));
    CHECK_EQ(t.fields.get("ALBUMARTIST"), std::string("Band, The"));

    Action fn;
    fn.type = ActionType::FormatValue;
    fn.field = "_FILENAME";
    fn.p1 = "$num(%track%,2) %title%";
    CHECK(applyAction(fn, t, ctx));
    CHECK_EQ(ctx.newPath, std::string("/music/Artist/Album/03 Some X (Studio).mp3"));

    Action gv;
    gv.type = ActionType::GuessValues;
    gv.p1 = "%album%";
    gv.p2 = "%comment% %dummy%";
    CHECK(applyAction(gv, t, ctx));
    CHECK_EQ(t.fields.get("COMMENT"), std::string("Greatest"));

    Action sp;
    sp.type = ActionType::SplitField;
    sp.field = "ARTIST";
    sp.p1 = ", ";
    CHECK(applyAction(sp, t, ctx));
    CHECK(t.fields.values("ARTIST")->size() == 2);
    Action mg;
    mg.type = ActionType::MergeFields;
    mg.field = "ARTIST";
    mg.p1 = " & ";
    CHECK(applyAction(mg, t, ctx));
    CHECK_EQ(t.fields.get("ARTIST"), std::string("Band & The"));

    Action rm;
    rm.type = ActionType::RemoveFields;
    rm.field = "COMMENT;ALBUM*";
    CHECK(applyAction(rm, t, ctx));
    CHECK(!t.fields.has("COMMENT") && !t.fields.has("ALBUM") && !t.fields.has("ALBUMARTIST"));
    Action rx;
    rx.type = ActionType::RemoveFieldsExcept;
    rx.field = "TITLE;TRACK";
    CHECK(applyAction(rx, t, ctx));
    CHECK(t.fields.list().size() == 2);

    // .mta round trip, including a replacement that is a single space.
    ActionGroup g;
    g.name = "test";
    Action sp2;
    sp2.type = ActionType::Replace;
    sp2.p1 = "_";
    sp2.p2 = " ";
    g.actions = {sp2, c, r, f};
    std::filesystem::create_directories(AT_TEST_TMP);
    CHECK(saveActionGroup(tmp("group.mta"), g));
    ActionGroup g2;
    CHECK(loadActionGroup(tmp("group.mta"), g2));
    CHECK(g2.actions.size() == 4);
    if (g2.actions.size() == 4) {
        CHECK_EQ(g2.actions[0].p2, std::string(" "));
        CHECK(g2.actions[1].type == ActionType::CaseConversion && g2.actions[1].mode == int(CaseMode::Mixed));
        CHECK_EQ(g2.actions[2].p2, std::string("$1, The"));
        CHECK_EQ(g2.actions[3].p1, std::string("%artist%"));
    }
    // An Mp3tag-style group (CRLF, Replace with flags 0).
    writeFile(tmp("mp3tag.mta"), "[#0]\r\nT=2\r\nF=_ALL\r\n1=%20\r\n2= \r\n3=0\r\n\r\n");
    ActionGroup g3;
    CHECK(loadActionGroup(tmp("mp3tag.mta"), g3) && g3.actions.size() == 1 && g3.actions[0].p2 == " " &&
          g3.actions[0].p1 == "%20");
}

static void testFiles() {
    namespace fs = std::filesystem;
    fs::remove_all(tmp("lib"));
    fs::create_directories(tmp("lib"));
    for (const char* ext : {"mp3", "flac", "wav"}) {
        std::string p = tmp(std::string("lib/a.") + ext);
        bool ok = std::string(ext) == "mp3" ? writeSilentMp3(p, 3) : std::string(ext) == "flac" ? writeSilentFlac(p, 3) : writeSilentWav(p, 3);
        CHECK(ok);
        Track t;
        CHECK(readTrack(p, t));
        if (!t.readOk) {
            std::printf("  cannot read %s: %s\n", p.c_str(), t.error.c_str());
            continue;
        }
        CHECK(t.info.length > 2.5 && t.info.length < 3.5);
        t.fields.set("TITLE", "Tïtle ✓");
        t.fields.setValues("ARTIST", {"One", "Two"});
        t.fields.set("TRACK", "4/10");
        t.fields.set("YEAR", "2001");
        t.fields.set("ALBUMARTIST", "Various");
        t.fields.set("MY CUSTOM FIELD", "custom");
        t.fields.set("MOOD", "calm");  // ID3v2.4-only frame (TMOO): kept as TXXX in v2.3
        t.fields.set("ALBUMSORT", "Album, The");
        Picture pic;
        pic.data = makePng(32, 32, 0xff0000);
        pic.mime = "image/png";
        pic.type = 4;
        pic.description = "back";
        t.pictures = {pic};
        std::string err;
        CHECK(writeTrack(t, WriteOptions(), err));
        Track r;
        CHECK(readTrack(p, r));
        CHECK_EQ(r.fields.get("TITLE"), std::string("Tïtle ✓"));
        CHECK_EQ(r.fields.get("TRACK"), std::string("4/10"));
        CHECK_EQ(r.fields.get("YEAR"), std::string("2001"));
        CHECK_EQ(r.fields.get("ALBUMARTIST"), std::string("Various"));
        CHECK_EQ(r.fields.get("MY CUSTOM FIELD"), std::string("custom"));
        CHECK_EQ(r.fields.get("MOOD"), std::string("calm"));
        CHECK_EQ(r.fields.get("ALBUMSORT"), std::string("Album, The"));
        if (std::string(ext) != "wav") CHECK_EQ(r.fields.get("ARTIST"), std::string("One\\\\Two"));
        CHECK(r.pictures.size() == 1);
        if (!r.pictures.empty()) {
            CHECK(r.pictures[0].data == pic.data);
            CHECK(r.pictures[0].type == 4);
            CHECK_EQ(r.pictures[0].description, std::string("back"));
        }
        if (std::string(ext) == "mp3") CHECK_EQ(r.tagTypes, std::string("ID3v2.3"));
        // Remove a field, then the whole tag.
        r.fields.remove("MY CUSTOM FIELD");
        CHECK(writeTrack(r, WriteOptions(), err));
        Track r2;
        readTrack(p, r2);
        CHECK(!r2.fields.has("MY CUSTOM FIELD"));
        CHECK(removeTags(r2, {}, err));
        CHECK(r2.fields.empty() && r2.pictures.empty());
    }
    // ID3v2.4 + ID3v1
    std::string p = tmp("lib/b.mp3");
    writeSilentMp3(p);
    Track t;
    readTrack(p, t);
    t.fields.set("TITLE", "v24");
    WriteOptions wo;
    wo.id3v2Version = 4;
    wo.id3v1 = Id3v1Mode::Write;
    std::string err;
    CHECK(writeTrack(t, wo, err));
    CHECK_EQ(t.tagTypes, std::string("ID3v2.4, ID3v1"));
    CHECK(removeTags(t, {"ID3v1"}, err));
    CHECK_EQ(t.tagTypes, std::string("ID3v2.4"));

    // Optional formats through ffmpeg, when available.
    if (std::system("command -v ffmpeg >/dev/null 2>&1") == 0) {
        for (const char* ext : {"ogg", "opus", "m4a"}) {
            std::string q = tmp(std::string("lib/f.") + ext);
            std::string cmd = "ffmpeg -loglevel quiet -y -f lavfi -i anullsrc=r=48000:cl=stereo -t 1 " +
                              std::string(std::string(ext) == "ogg" ? "-c:a libvorbis " : "") + "\"" + q + "\"";
            if (std::system(cmd.c_str()) != 0) continue;
            Track x;
            CHECK(readTrack(q, x));
            x.fields.set("TITLE", std::string("ffmpeg ") + ext);
            x.fields.set("TRACK", "2");
            Picture pc;
            pc.data = makePng(16, 16, 0x00ff00);
            pc.mime = "image/png";
            x.pictures = {pc};
            CHECK(writeTrack(x, WriteOptions(), err));
            Track y;
            readTrack(q, y);
            CHECK_EQ(y.fields.get("TITLE"), std::string("ffmpeg ") + ext);
            CHECK_EQ(y.fields.get("TRACK"), std::string("2"));
            CHECK(y.pictures.size() == 1);
        }
    } else {
        std::printf("  (ffmpeg not found: skipping Ogg/Opus/MP4 round trips)\n");
    }

    // Demo library + listing + run actions + rename
    fs::remove_all(tmp("demo"));
    CHECK(makeDemoLibrary(tmp("demo"), err));
    auto files = listAudioFiles(tmp("demo"), true);
    CHECK(files.size() == 10);
    auto tracks = readTracks(files, nullptr);
    CHECK(tracks.size() == 10);
    int withCover = 0;
    for (auto& x : tracks) withCover += x.pictures.empty() ? 0 : 1;
    CHECK(withCover == 5);
    std::vector<Track*> sel;
    for (auto& x : tracks)
        if (x.path.find("Unsorted") != std::string::npos) sel.push_back(&x);
    CHECK(sel.size() == 3);
    Action guess;
    guess.type = ActionType::GuessValues;
    guess.p1 = "%_filename%";
    guess.p2 = "%artist% - %title%";
    Action ren;
    ren.type = ActionType::FormatValue;
    ren.field = "_FILENAME";
    ren.p1 = "%title% by %artist%";
    auto res = runActions({guess, ren}, sel, WriteOptions(), RenameOptions());
    CHECK(res.changed == 3 && res.renamed == 3);
    CHECK(fileExists(tmp("demo/Unsorted/Steam Engine by Copper Kettle.wav")));
    Track back;
    readTrack(tmp("demo/Unsorted/Steam Engine by Copper Kettle.wav"), back);
    CHECK_EQ(back.fields.get("ARTIST"), std::string("Copper Kettle"));

    // Import cover from folder.png
    std::vector<Track*> boats;
    for (auto& x : tracks)
        if (x.path.find("harbour") != std::string::npos) boats.push_back(&x);
    Action ic;
    ic.type = ActionType::ImportCover;
    ic.p1 = "folder.*";
    ic.mode = 3;
    res = runActions({ic}, boats, WriteOptions(), RenameOptions());
    CHECK(res.changed >= 2);
    for (auto* b : boats) CHECK(b->pictures.size() == 1);
    // Adjust cover
    Action ac;
    ac.type = ActionType::AdjustCover;
    ac.p1 = "100";
    res = runActions({ac}, boats, WriteOptions(), RenameOptions());
    int w = 0, h = 0;
    CHECK(imageSize(boats[0]->pictures[0].data, w, h) && w == 100 && h == 100);

    // Export
    ExportTemplate et;
    CHECK(loadExportTemplate(std::string(AT_TEST_TMP) + "/../../data/export/csv.mte", et, err) ||
          loadExportTemplate(bundledDataDir() + "/export/csv.mte", et, err));
    std::vector<const Track*> ct;
    for (auto& x : tracks) ct.push_back(&x);
    CHECK(exportToFile(et, ct, tmp("out.csv"), false, false, err));
    std::string csv;
    readFile(tmp("out.csv"), csv);
    CHECK(csv.find("Magnetic North") != std::string::npos);

    ExportTemplate nested;
    nested.body = "H:%_total_files%\n$loop(%album%)[%album%]\n$loop(%_filename_ext%) %_counter%.%title%\n$loopend()$loopend()F";
    std::string outp = renderExport(nested, ct, "");
    CHECK(outp.find("[Aurora Fields]\n 1.First Light\n 2.Polar Drift") != std::string::npos);
    CHECK(startsWith(outp, "H:10\n") && endsWith(outp, "F"));

    // Playlist write/read
    PlaylistOptions po;
    CHECK(writePlaylist(tmp("demo/list.m3u8"), ct, po, err));
    auto back2 = readPlaylist(tmp("demo/list.m3u8"));
    CHECK(back2.size() == ct.size());
    auto plan = planPlaylists(ct, "%album%", "%album%", tmp("pl"), true);
    CHECK(plan.size() >= 3);
}

static void testTagSources() {
    const char* mb = R"J({"id":"aaaaaaaa-1111-2222-3333-444444444444","title":"Album","date":"2003-05-01","country":"GB",
      "status":"Official","barcode":"123","artist-credit":[{"name":"A","joinphrase":" & ","artist":{"id":"x1"}},{"name":"B","artist":{"id":"x2"}}],
      "label-info":[{"label":{"name":"Lbl"},"catalog-number":"CAT1"}],
      "release-group":{"id":"rg","primary-type":"Album","first-release-date":"2002","genres":[{"name":"rock","count":3}]},
      "cover-art-archive":{"front":true},
      "media":[{"position":1,"format":"CD","tracks":[{"id":"t1","number":"1","title":"One","length":180000,"recording":{"id":"r1","isrcs":["GB1"]}},
                                                {"id":"t2","number":"2","title":"Two","length":200000,"artist-credit":[{"name":"C"}],"recording":{"id":"r2"}}]},
               {"position":2,"format":"CD","tracks":[{"id":"t3","number":"1","title":"Three","recording":{"id":"r3","length":1000}}]}]})J";
    TsRelease r;
    std::string err;
    CHECK(parseMbRelease(mb, r, err));
    CHECK(r.tracks.size() == 3 && r.discCount == 2);
    CHECK_EQ(r.artist, std::string("A & B"));
    CHECK_EQ(r.format, std::string("2xCD"));
    Track t;
    TsApply opt;
    applyRelease(r, 1, t, opt);
    CHECK_EQ(t.fields.get("TITLE"), std::string("Two"));
    CHECK_EQ(t.fields.get("ARTIST"), std::string("C"));
    CHECK_EQ(t.fields.get("TRACK"), std::string("2"));
    CHECK_EQ(t.fields.get("TOTALTRACKS"), std::string("2"));
    CHECK_EQ(t.fields.get("GENRE"), std::string("Rock"));
    CHECK_EQ(t.fields.get("MUSICBRAINZ_TRACKID"), std::string("r2"));
    applyRelease(r, 2, t, opt);
    CHECK_EQ(t.fields.get("DISCNUMBER"), std::string("2"));
    CHECK_EQ(t.fields.get("TRACK"), std::string("1"));

    const char* dg = R"J({"id":42,"title":"Rel","artists":[{"name":"Band (2)","join":"Feat."},{"name":"Guest*"}],"year":1990,
      "released":"1990-03-00","country":"US","labels":[{"name":"L (3)","catno":"X-1"}],"formats":[{"name":"Vinyl","qty":"2"}],
      "genres":["Electronic"],"styles":["House","Techno"],
      "tracklist":[{"position":"A1","title":"S1","duration":"3:05","type_":"track"},{"position":"","title":"Side B","type_":"heading"},
                   {"position":"B1","title":"S2","duration":"1:00:01","type_":"track","artists":[{"name":"Other"}]}]})J";
    CHECK(parseDiscogsRelease(dg, r, err));
    CHECK_EQ(r.artist, std::string("Band Feat. Guest"));
    CHECK(r.tracks.size() == 2);
    if (r.tracks.size() == 2) {
        CHECK(r.tracks[1].length == 3601);
        CHECK_EQ(r.tracks[1].artist, std::string("Other"));
    }
    CHECK_EQ(r.label, std::string("L"));
    CHECK_EQ(r.albumFields.get("STYLE"), std::string("House\\\\Techno"));
}

// A mono 16-bit WAV of one tone, loud enough for a real loudness reading.
static void writeTone(const std::string& path, double hz, double amplitude, double seconds = 3.0) {
    const uint32_t rate = 44100, n = uint32_t(rate * seconds), bytes = n * 2;
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    f.write("data", 4); u32(bytes);
    for (uint32_t i = 0; i < n; i++) u16(uint16_t(int16_t(std::sin(2 * M_PI * hz * i / rate) * amplitude * 32767)));
}

static void testReplayGain() {
    using G = ReplayGainOptions::Group;
    Track a1, a2, b1, loose, c1;
    a1.path = "/m/A/01.flac"; a1.fields.set("ALBUM", "One"); a1.fields.set("ALBUMARTIST", "X");
    a2.path = "/m/A/02.flac"; a2.fields.set("ALBUM", "one"); a2.fields.set("ALBUMARTIST", "x");
    b1.path = "/m/B/01.flac"; b1.fields.set("ALBUM", "One"); b1.fields.set("ALBUMARTIST", "X");
    loose.path = "/m/A/03.flac";
    c1.path = "/m/A/04.flac"; c1.fields.set("ALBUM", "Two");
    std::vector<const Track*> ts = {&a1, &a2, &b1, &loose, &c1};

    auto none = replayGainGroups(ts, G::None);
    CHECK(none.size() == 1 && none[0].files.size() == 5 && !none[0].album);
    auto all = replayGainGroups(ts, G::All);
    CHECK(all.size() == 1 && all[0].album);
    auto folder = replayGainGroups(ts, G::Folder);
    CHECK(folder.size() == 2);
    if (folder.size() == 2) {
        CHECK(folder[0].files.size() == 4 && folder[0].album);
        CHECK(folder[1].files.size() == 1 && !folder[1].album);   // one file is no album
        CHECK_EQ(folder[0].name, std::string("/m/A"));
    }
    // By tag: the same album in two folders is two albums, the name ignores case, untagged files stay alone.
    auto tag = replayGainGroups(ts, G::AlbumTag);
    CHECK(tag.size() == 4);
    if (tag.size() == 4) {
        CHECK(tag[0].files.size() == 2 && tag[0].album);
        CHECK_EQ(tag[0].name, std::string("X - One"));
        CHECK(tag[1].files.size() == 1 && !tag[1].album);
        CHECK(tag[2].files.size() == 1 && tag[2].name.empty());
        CHECK_EQ(tag[3].name, std::string("Two"));
    }
    CHECK(replayGainGroups({}, G::Folder).empty());

    ReplayGainOptions o;
    ReplayGainGroup g;
    g.files = {"/m/a.flac", "-odd name.mp3"};
    g.album = true;
    CHECK_EQ(join(rsgainCommand("rsgain", o, ReplayGainMode::Write, g), " "),
             std::string("rsgain custom -O -s i -a -l -18 -c p -- /m/a.flac -odd name.mp3"));
    g.album = false;
    o.target = -14.5; o.clip = 'a'; o.maxPeak = -1; o.truePeak = true; o.skipExisting = true; o.lowercase = true;
    o.id3v2Version = 4; o.opusMode = 'r'; o.keepFileTime = true;
    CHECK_EQ(join(rsgainCommand("rsgain", o, ReplayGainMode::Scan, g), " "),
             std::string("rsgain custom -O -s s -l -14.5 -c a -m -1 -t -S -L -I 4 -o r -p -- /m/a.flac -odd name.mp3"));
    // Removing takes no measuring options.
    CHECK_EQ(join(rsgainCommand("rsgain", o, ReplayGainMode::Remove, g), " "),
             std::string("rsgain custom -O -s d -p -- /m/a.flac -odd name.mp3"));

    std::string err;
    CHECK(checkReplayGainOptions(ReplayGainOptions(), err));
    ReplayGainOptions bad;
    bad.target = -31; CHECK(!checkReplayGainOptions(bad, err));
    bad = ReplayGainOptions(); bad.clip = 'x'; CHECK(!checkReplayGainOptions(bad, err));
    bad = ReplayGainOptions(); bad.maxPeak = 1; CHECK(!checkReplayGainOptions(bad, err));
    bad = ReplayGainOptions(); bad.opusMode = 'z'; CHECK(!checkReplayGainOptions(bad, err));
    bad = ReplayGainOptions(); bad.id3v2Version = 2; CHECK(!checkReplayGainOptions(bad, err));

    auto rows = parseRsgainOutput("sep=\t\nFilename\tLoudness (LUFS)\tGain (dB)\tPeak\t Peak (dB)\tPeak Type\tClipping Adjustment?\r\n"
                                  "01 a.flac\t-9.52\t-8.48\t0.891251\t-1.00\tSample\tN\n"
                                  "02\tb.mp3\n"
                                  "03.flac\t-\xE2\x88\x9E\t0.00\t0.000000\t-\xE2\x88\x9E\tSample\tY\n"
                                  "Album\t-10.10\t-7.90\t0.891251\t-1.00\tSample\tN\n");
    CHECK(rows.size() == 3);
    if (rows.size() == 3) {
        CHECK_EQ(rows[0].path, std::string("01 a.flac"));
        CHECK_EQ(rows[0].gain, std::string("-8.48"));
        CHECK_EQ(rows[0].peak, std::string("0.891251"));
        CHECK(!rows[0].album && !rows[0].clipAdjusted);
        CHECK(rows[1].clipAdjusted);
        CHECK(rows[2].album);
        CHECK_EQ(rows[2].loudness, std::string("-10.10"));
    }
    CHECK(parseRsgainOutput("").empty());
    CHECK(parseRsgainOutput("some message\n").empty());

    Fields f;
    CHECK_EQ(replayGainSummary(f), std::string(""));
    f.set("REPLAYGAIN_TRACK_GAIN", "-8.48 dB");
    CHECK_EQ(replayGainSummary(f), std::string("track -8.48 dB"));
    f.set("REPLAYGAIN_ALBUM_GAIN", "-7.90 dB");
    CHECK_EQ(replayGainSummary(f), std::string("track -8.48 dB, album -7.90 dB"));
    Fields opus;
    opus.set("R128_TRACK_GAIN", "-512");
    CHECK_EQ(replayGainSummary(opus), std::string("track -2.00 dB (R128)"));

    AppSettings as;
    CHECK(as.replayGain.group == G::Folder && as.replayGain.target == -18.0 && as.replayGain.clip == 'p');

    // With rsgain installed: measure, write and remove on real audio.
    if (findRsgain().empty()) {
        std::printf("rsgain not installed: its run is not tested\n");
        return;
    }
    std::string dir = tmp("rg");
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir + "/album");
    std::string loud = dir + "/album/-loud.wav", quiet = dir + "/album/quiet one.wav";   // a name like an option
    writeTone(loud, 440, 0.8);
    writeTone(quiet, 660, 0.1);
    Track tl, tq;
    CHECK(readTrack(loud, tl) && readTrack(quiet, tq));
    std::vector<const Track*> two = {&tl, &tq};
    ReplayGainOptions ro;
    ReplayGainReport scan;
    size_t calls = 0, lastDone = 0;
    CHECK(runReplayGain(replayGainGroups(two, G::Folder), ro, ReplayGainMode::Scan, scan,
                        [&](size_t done, size_t, const std::string&) { calls++; lastDone = done; }));
    CHECK(calls == 2 && lastDone == 2);
    CHECK(scan.rows.size() == 3 && scan.errors.empty());
    double gl = 0, gq = 0;
    bool album = false;
    for (const auto& r : scan.rows) {
        if (r.album) album = true;
        else if (r.path == loud) gl = std::atof(r.gain.c_str());
        else if (r.path == quiet) gq = std::atof(r.gain.c_str());
    }
    CHECK(album);
    CHECK(gl < 0 && gq > 0 && gq - gl > 15);   // 0.8 against 0.1 is 18 dB
    CHECK(readTrack(loud, tl) && replayGainSummary(tl.fields).empty());   // a scan changes nothing

    ReplayGainReport wr;
    CHECK(runReplayGain(replayGainGroups(two, G::Folder), ro, ReplayGainMode::Write, wr));
    CHECK(readTrack(loud, tl) && readTrack(quiet, tq));
    CHECK(std::fabs(std::atof(tl.fields.first("REPLAYGAIN_TRACK_GAIN").c_str()) - gl) < 0.05);
    CHECK(std::fabs(std::atof(tq.fields.first("REPLAYGAIN_TRACK_GAIN").c_str()) - gq) < 0.05);
    CHECK(!tl.fields.first("REPLAYGAIN_ALBUM_GAIN").empty());
    CHECK_EQ(tl.fields.first("REPLAYGAIN_ALBUM_GAIN"), tq.fields.first("REPLAYGAIN_ALBUM_GAIN"));
    CHECK(!tl.fields.first("REPLAYGAIN_TRACK_PEAK").empty());

    // Track gain only leaves no album gain behind when asked on its own file set.
    ReplayGainReport rm;
    CHECK(runReplayGain(replayGainGroups(two, G::None), ro, ReplayGainMode::Remove, rm));
    CHECK(readTrack(loud, tl) && replayGainSummary(tl.fields).empty());
    CHECK(readTrack(quiet, tq) && replayGainSummary(tq.fields).empty());

    // A file that is gone is reported, not swallowed.
    Track gone;
    gone.path = dir + "/album/missing.wav";
    std::vector<const Track*> one = {&gone};
    ReplayGainReport fail;
    CHECK(!runReplayGain(replayGainGroups(one, G::None), ro, ReplayGainMode::Scan, fail));
    CHECK(fail.errors.size() == 1 && fail.rows.empty());
    if (!fail.errors.empty()) CHECK(fail.errors[0].find("does not exist") != std::string::npos);
}

int main() {
    std::filesystem::create_directories(AT_TEST_TMP);
    testText();
    testScript();
    testFilter();
    testGuess();
    testActions();
    testFiles();
    testTagSources();
    testReplayGain();
    std::printf("%d passed, %d failed\n", gPass, gFail);
    return gFail ? 1 : 0;
}
