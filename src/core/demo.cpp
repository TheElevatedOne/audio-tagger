#include "demo.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>

#include <cstdint>

#include "textutil.hpp"
#include "track.hpp"

namespace at {

bool writeSilentMp3(const std::string& path, double seconds) {
    // MPEG-1 Layer III, 128 kbit/s, 44.1 kHz, joint stereo, no padding: 417-byte frames of digital silence.
    int frames = std::max(1, int(seconds * 44100.0 / 1152.0 + 0.5));
    std::string frame(417, '\0');
    frame[0] = char(0xFF);
    frame[1] = char(0xFB);
    frame[2] = char(0x90);
    frame[3] = char(0x44);
    std::string data;
    data.reserve(size_t(frames) * frame.size());
    for (int i = 0; i < frames; i++) data += frame;
    return writeFile(path, data);
}

bool writeSilentFlac(const std::string& path, double seconds) {
    std::string d = "fLaC";
    // STREAMINFO, last metadata block.
    d += char(0x80);
    d += std::string("\x00\x00\x22", 3);
    auto put16 = [&](unsigned v) {
        d += char(v >> 8);
        d += char(v & 0xff);
    };
    auto put24 = [&](unsigned v) {
        d += char(v >> 16);
        d += char((v >> 8) & 0xff);
        d += char(v & 0xff);
    };
    put16(4096);
    put16(4096);
    put24(0);
    put24(0);
    uint64_t rate = 44100, ch = 2 - 1, bps = 16 - 1, total = uint64_t(seconds * 44100);
    uint64_t packed = (rate << 44) | (ch << 41) | (bps << 36) | (total & 0xFFFFFFFFFull);
    for (int i = 7; i >= 0; i--) d += char((packed >> (i * 8)) & 0xff);
    d += std::string(16, '\0');  // MD5 unknown
    // A short stand-in for the audio frames (players will reject it; taggers only need the metadata).
    d += std::string("\xFF\xF8", 2) + std::string(64, '\0');
    return writeFile(path, d);
}

bool writeSilentWav(const std::string& path, double seconds) {
    uint32_t rate = 8000, n = uint32_t(seconds * rate);
    uint32_t dataBytes = n * 2;
    std::string d = "RIFF";
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) d += char((v >> (8 * i)) & 0xff);
    };
    auto put16 = [&](uint16_t v) {
        d += char(v & 0xff);
        d += char(v >> 8);
    };
    put32(36 + dataBytes);
    d += "WAVEfmt ";
    put32(16);
    put16(1);
    put16(1);
    put32(rate);
    put32(rate * 2);
    put16(2);
    put16(16);
    d += "data";
    put32(dataBytes);
    d += std::string(dataBytes, '\0');
    return writeFile(path, d);
}

std::string makePng(int w, int h, unsigned rgb) {
    GdkPixbuf* pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h);
    gdk_pixbuf_fill(pb, (rgb << 8) | 0xffu);
    // A darker diagonal band so different covers are easy to tell apart.
    int rs = gdk_pixbuf_get_rowstride(pb);
    guchar* px = gdk_pixbuf_get_pixels(pb);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (std::abs(x - y) < w / 10) {
                guchar* p = px + y * rs + x * 3;
                p[0] = guchar(p[0] / 2);
                p[1] = guchar(p[1] / 2);
                p[2] = guchar(p[2] / 2);
            }
    gchar* buf = nullptr;
    gsize len = 0;
    std::string out;
    if (gdk_pixbuf_save_to_buffer(pb, &buf, &len, "png", nullptr, nullptr)) out.assign(buf, len);
    g_free(buf);
    g_object_unref(pb);
    return out;
}

namespace {

struct DemoFile {
    const char* rel;
    const char* title;
    const char* artist;
    const char* album;
    const char* year;
    const char* track;
    const char* genre;
    unsigned cover;  // 0 = none
};

}  // namespace

bool makeDemoLibrary(const std::string& dir, std::string& err) {
    static const DemoFile files[] = {
        {"Northern Lights/Aurora Fields (2021)/01 - First Light.mp3", "First Light", "Northern Lights", "Aurora Fields", "2021", "1", "Ambient", 0x3060a0},
        {"Northern Lights/Aurora Fields (2021)/02 - Polar Drift.mp3", "Polar Drift", "Northern Lights", "Aurora Fields", "2021", "2", "Ambient", 0x3060a0},
        {"Northern Lights/Aurora Fields (2021)/03 - Magnetic North.mp3", "Magnetic North", "Northern Lights", "Aurora Fields", "2021", "3", "Ambient", 0x3060a0},
        {"Northern Lights/Aurora Fields (2021)/04 - Solar Wind.mp3", "Solar Wind", "Northern Lights", "Aurora Fields", "2021", "4", "Ambient", 0x3060a0},
        {"The Paper Boats/harbour songs/01_low_tide.flac", "low tide", "the paper boats", "harbour songs", "2019", "", "folk", 0xc08030},
        {"The Paper Boats/harbour songs/02_rope_and_anchor.flac", "rope and anchor", "the paper boats", "harbour songs", "2019", "", "folk", 0},
        {"The Paper Boats/harbour songs/03_lighthouse_keeper.flac", "lighthouse keeper", "the paper boats", "harbour songs", "2019", "", "folk", 0},
        {"Unsorted/Copper Kettle - Steam Engine.wav", "", "", "", "", "", "", 0},
        {"Unsorted/Copper Kettle - Brass Section.wav", "", "", "", "", "", "", 0},
        {"Unsorted/Glass Garden - Greenhouse Effect.mp3", "", "", "", "", "", "", 0},
    };
    for (const auto& f : files) {
        std::string path = joinPath(dir, f.rel);
        makeDirs(dirName(path));
        std::string ext = extension(path);
        bool ok = ext == "mp3" ? writeSilentMp3(path, 2.0 + f.track[0] % 5) : ext == "flac" ? writeSilentFlac(path, 3.0) : writeSilentWav(path, 1.5);
        if (!ok) {
            err = "Cannot write " + path;
            return false;
        }
        Track t;
        if (!readTrack(path, t)) {
            err = "Cannot read back " + path + ": " + t.error;
            return false;
        }
        if (*f.title) {
            t.fields.set("TITLE", f.title);
            t.fields.set("ARTIST", f.artist);
            t.fields.set("ALBUM", f.album);
            t.fields.set("YEAR", f.year);
            t.fields.set("TRACK", f.track);
            t.fields.set("GENRE", f.genre);
            if (std::string(f.artist) == "Northern Lights") t.fields.set("ALBUMARTIST", f.artist);
        }
        if (f.cover) {
            Picture p;
            p.data = makePng(300, 300, f.cover);
            p.mime = "image/png";
            p.type = 3;
            t.pictures.push_back(p);
        }
        WriteOptions wo;
        if (!writeTrack(t, wo, err)) return false;
    }
    // A folder image for the "Import cover" action.
    writeFile(joinPath(dir, "The Paper Boats/harbour songs/folder.png"), makePng(400, 400, 0x40a060));
    return true;
}

}  // namespace at
