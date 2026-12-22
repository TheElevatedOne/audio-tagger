#include "track.hpp"

#include <sys/stat.h>
#include <taglib/aifffile.h>
#include <taglib/apefile.h>
#include <taglib/apetag.h>
#include <taglib/asffile.h>
#include <taglib/dsdifffile.h>
#include <taglib/dsffile.h>
#include <taglib/fileref.h>
#include <taglib/flacfile.h>
#include <taglib/id3v1genres.h>
#include <taglib/id3v1tag.h>
#include <taglib/id3v2tag.h>
#include <taglib/textidentificationframe.h>
#include <taglib/matroskafile.h>
#include <taglib/mp4file.h>
#include <taglib/mpcfile.h>
#include <taglib/mpegfile.h>
#include <taglib/xingheader.h>
#include <taglib/oggflacfile.h>
#include <taglib/opusfile.h>
#include <taglib/speexfile.h>
#include <taglib/trueaudiofile.h>
#include <taglib/tpropertymap.h>
#include <taglib/vorbisfile.h>
#include <taglib/wavfile.h>
#include <taglib/wavpackfile.h>
#include <fcntl.h>

#include <algorithm>
#include <filesystem>
#include <thread>

#include "textutil.hpp"

namespace at {

// ---------------------------------------------------------------------------------------------
// Fields

namespace {

std::string normName(const std::string& n) { return asciiUpper(trim(n)); }

}  // namespace

bool Fields::has(const std::string& name) const { return values(name) != nullptr; }

const std::vector<std::string>* Fields::values(const std::string& name) const {
    std::string n = normName(name);
    for (const auto& f : list_)
        if (f.name == n) return &f.values;
    return nullptr;
}

std::string Fields::get(const std::string& name) const {
    const auto* v = values(name);
    return v ? join(*v, kMultiSep) : "";
}

std::string Fields::first(const std::string& name) const {
    const auto* v = values(name);
    return v && !v->empty() ? (*v)[0] : "";
}

void Fields::set(const std::string& name, const std::string& text) {
    if (text.empty()) {
        remove(name);
        return;
    }
    setValues(name, split(text, kMultiSep));
}

void Fields::setValues(const std::string& name, std::vector<std::string> values) {
    values.erase(std::remove_if(values.begin(), values.end(), [](const std::string& s) { return s.empty(); }),
                 values.end());
    std::string n = normName(name);
    if (n.empty()) return;
    if (values.empty()) {
        remove(n);
        return;
    }
    for (auto& f : list_)
        if (f.name == n) {
            f.values = std::move(values);
            return;
        }
    list_.push_back({n, std::move(values)});
}

void Fields::add(const std::string& name, const std::string& value) {
    if (value.empty()) return;
    std::string n = normName(name);
    for (auto& f : list_)
        if (f.name == n) {
            f.values.push_back(value);
            return;
        }
    list_.push_back({n, {value}});
}

void Fields::remove(const std::string& name) {
    std::string n = normName(name);
    list_.erase(std::remove_if(list_.begin(), list_.end(), [&](const Field& f) { return f.name == n; }), list_.end());
}

bool Fields::operator==(const Fields& o) const {
    if (list_.size() != o.list_.size()) return false;
    for (const auto& f : list_) {
        const auto* v = o.values(f.name);
        if (!v || *v != f.values) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Pictures

const std::vector<std::string>& pictureTypeNames() {
    static const std::vector<std::string> names = {
        "Other",          "File Icon",          "Other File Icon",  "Front Cover",          "Back Cover",
        "Leaflet Page",   "Media",              "Lead Artist",      "Artist",               "Conductor",
        "Band",           "Composer",           "Lyricist",         "Recording Location",   "During Recording",
        "During Performance", "Movie Screen Capture", "Coloured Fish", "Illustration",     "Band Logo",
        "Publisher Logo"};
    return names;
}

std::string pictureTypeName(int type) {
    const auto& n = pictureTypeNames();
    return type >= 0 && size_t(type) < n.size() ? n[size_t(type)] : "Other";
}

int pictureTypeFromName(const std::string& name) {
    auto squash = [](const std::string& s) {
        std::string o;
        for (char c : asciiLower(s))
            if (c != ' ' && c != '_' && c != '-') o += c;
        return o;
    };
    std::string s = squash(name);
    if (s == "coloredfish") return 17;
    if (s == "fileicon32x32" || s == "32x32fileicon") return 1;
    if (s == "frontcover" || s == "cover" || s == "coverfront") return 3;
    if (s == "backcover" || s == "coverback") return 4;
    const auto& n = pictureTypeNames();
    for (size_t i = 0; i < n.size(); i++)
        if (squash(n[i]) == s) return int(i);
    if (isNumber(name)) return int(leadingInt(name));
    return -1;
}

std::string imageMime(const std::string& d) {
    if (d.size() >= 3 && (unsigned char)d[0] == 0xFF && (unsigned char)d[1] == 0xD8) return "image/jpeg";
    if (d.size() >= 8 && d.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0) return "image/png";
    if (d.size() >= 6 && (d.compare(0, 6, "GIF87a") == 0 || d.compare(0, 6, "GIF89a") == 0)) return "image/gif";
    if (d.size() >= 2 && d.compare(0, 2, "BM") == 0) return "image/bmp";
    if (d.size() >= 12 && d.compare(0, 4, "RIFF") == 0 && d.compare(8, 4, "WEBP") == 0) return "image/webp";
    return "image/jpeg";
}

bool imageSize(const std::string& d, int& w, int& h) {
    auto u8 = [&](size_t i) { return (unsigned)(unsigned char)d[i]; };
    if (d.size() >= 24 && d.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0) {
        w = int(u8(16) << 24 | u8(17) << 16 | u8(18) << 8 | u8(19));
        h = int(u8(20) << 24 | u8(21) << 16 | u8(22) << 8 | u8(23));
        return true;
    }
    if (d.size() >= 10 && d.compare(0, 3, "GIF") == 0) {
        w = int(u8(6) | u8(7) << 8);
        h = int(u8(8) | u8(9) << 8);
        return true;
    }
    if (d.size() >= 4 && u8(0) == 0xFF && u8(1) == 0xD8) {
        size_t i = 2;
        while (i + 9 < d.size()) {
            if (u8(i) != 0xFF) {
                i++;
                continue;
            }
            unsigned m = u8(i + 1);
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
                i += 2;
                continue;
            }
            size_t len = u8(i + 2) << 8 | u8(i + 3);
            if ((m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) || (m >= 0xC9 && m <= 0xCB) ||
                (m >= 0xCD && m <= 0xCF)) {
                h = int(u8(i + 5) << 8 | u8(i + 6));
                w = int(u8(i + 7) << 8 | u8(i + 8));
                return true;
            }
            i += 2 + len;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Field name mapping between TagLib property names and Mp3tag names

namespace {

const std::vector<std::pair<const char*, const char*>>& nameMap() {
    // TagLib property name -> Mp3tag field name
    static const std::vector<std::pair<const char*, const char*>> m = {
        {"TRACKNUMBER", "TRACK"},          {"DATE", "YEAR"},           {"LYRICS", "UNSYNCEDLYRICS"},
        {"TRACKTOTAL", "TOTALTRACKS"},     {"DISCTOTAL", "TOTALDISCS"}, {"ORIGINALDATE", "ORIGYEAR"},
    };
    return m;
}

std::string fromTagLibName(const std::string& n) {
    for (const auto& [a, b] : nameMap())
        if (n == a) return b;
    return n;
}

std::string toTagLibName(const std::string& n) {
    for (const auto& [a, b] : nameMap())
        if (n == b) return a;
    return n;
}

std::string str(const TagLib::String& s) { return s.to8Bit(true); }
TagLib::String tstr(const std::string& s) { return TagLib::String(s, TagLib::String::UTF8); }

void statFile(const std::string& path, Track& t) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0) {
        t.fileSize = (long long)st.st_size;
        t.mtime = (long long)st.st_mtime;
        t.ctime = (long long)st.st_ctime;
    }
}

void readAudio(TagLib::File* file, TagLib::AudioProperties* ap, Track& t) {
    AudioInfo& in = t.info;
    if (ap) {
        in.bitrate = ap->bitrate();
        in.sampleRate = ap->sampleRate();
        in.channels = ap->channels();
        in.length = ap->lengthInMilliseconds() / 1000.0;
    }
    in.mode = in.channels == 1 ? "Mono" : in.channels == 2 ? "Stereo" : in.channels > 2 ? std::to_string(in.channels) + " channels" : "";
    std::vector<std::string> tags;
    if (auto* f = dynamic_cast<TagLib::MPEG::File*>(file)) {
        auto* p = f->audioProperties();
        in.format = "MP3";
        if (p) {
            const char* ver = p->version() == TagLib::MPEG::Header::Version1   ? "1"
                              : p->version() == TagLib::MPEG::Header::Version2 ? "2"
                                                                               : "2.5";
            in.codec = std::string("MPEG-") + ver + " Layer " + std::to_string(p->layer());
            if (p->layer() == 2) in.format = "MP2";
            switch (p->channelMode()) {
            case TagLib::MPEG::Header::Stereo: in.mode = "Stereo"; break;
            case TagLib::MPEG::Header::JointStereo: in.mode = "Joint Stereo"; break;
            case TagLib::MPEG::Header::DualChannel: in.mode = "Dual Channel"; break;
            case TagLib::MPEG::Header::SingleChannel: in.mode = "Mono"; break;
            }
            in.vbr = p->xingHeader() != nullptr;
        }
        if (f->hasID3v2Tag()) tags.push_back("ID3v2." + std::to_string(f->ID3v2Tag()->header()->majorVersion()));
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
        if (f->hasAPETag()) tags.push_back("APEv2");
    } else if (auto* f = dynamic_cast<TagLib::FLAC::File*>(file)) {
        in.format = in.codec = "FLAC";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        if (f->hasXiphComment()) tags.push_back("FLAC");
        if (f->hasID3v2Tag()) tags.push_back("ID3v2");
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
    } else if (dynamic_cast<TagLib::Ogg::Vorbis::File*>(file)) {
        in.format = "OGG";
        in.codec = "Vorbis";
        tags.push_back("Vorbis Comment");
    } else if (dynamic_cast<TagLib::Ogg::Opus::File*>(file)) {
        in.format = "OPUS";
        in.codec = "Opus";
        tags.push_back("Vorbis Comment");
    } else if (dynamic_cast<TagLib::Ogg::FLAC::File*>(file)) {
        in.format = "OGG";
        in.codec = "FLAC (Ogg)";
        tags.push_back("Vorbis Comment");
    } else if (dynamic_cast<TagLib::Ogg::Speex::File*>(file)) {
        in.format = "SPX";
        in.codec = "Speex";
        tags.push_back("Vorbis Comment");
    } else if (auto* f = dynamic_cast<TagLib::MP4::File*>(file)) {
        in.format = "MP4";
        auto* p = f->audioProperties();
        in.codec = "AAC";
        if (p) {
            in.bitsPerSample = p->bitsPerSample();
            if (p->codec() == TagLib::MP4::Properties::ALAC) in.codec = "ALAC";
            else if (p->codec() == TagLib::MP4::Properties::Unknown) in.codec = str(p->codecId());
        }
        tags.push_back("MP4");
    } else if (auto* f = dynamic_cast<TagLib::ASF::File*>(file)) {
        in.format = "WMA";
        in.codec = f->audioProperties() ? str(f->audioProperties()->codecName()) : "WMA";
        if (in.codec.empty()) in.codec = "WMA";
        tags.push_back("WMA");
    } else if (auto* f = dynamic_cast<TagLib::APE::File*>(file)) {
        in.format = "APE";
        in.codec = "Monkey's Audio";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        if (f->hasAPETag()) tags.push_back("APEv2");
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
    } else if (auto* f = dynamic_cast<TagLib::WavPack::File*>(file)) {
        in.format = "WV";
        in.codec = "WavPack";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        if (f->hasAPETag()) tags.push_back("APEv2");
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
    } else if (auto* f = dynamic_cast<TagLib::MPC::File*>(file)) {
        in.format = "MPC";
        in.codec = "Musepack";
        if (f->hasAPETag()) tags.push_back("APEv2");
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
    } else if (auto* f = dynamic_cast<TagLib::RIFF::WAV::File*>(file)) {
        in.format = "WAV";
        in.codec = "PCM";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        if (f->hasID3v2Tag()) tags.push_back("ID3v2." + std::to_string(f->ID3v2Tag()->header()->majorVersion()));
        if (f->hasInfoTag()) tags.push_back("RIFF Info");
    } else if (auto* f = dynamic_cast<TagLib::RIFF::AIFF::File*>(file)) {
        in.format = "AIFF";
        in.codec = "PCM";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        if (f->hasID3v2Tag()) tags.push_back("ID3v2");
    } else if (auto* f = dynamic_cast<TagLib::DSF::File*>(file)) {
        in.format = "DSF";
        in.codec = "DSD";
        if (f->audioProperties()) in.bitsPerSample = f->audioProperties()->bitsPerSample();
        tags.push_back("ID3v2");
    } else if (dynamic_cast<TagLib::DSDIFF::File*>(file)) {
        in.format = "DFF";
        in.codec = "DSD";
        tags.push_back("ID3v2");
    } else if (auto* f = dynamic_cast<TagLib::TrueAudio::File*>(file)) {
        in.format = "TTA";
        in.codec = "True Audio";
        if (f->hasID3v2Tag()) tags.push_back("ID3v2");
        if (f->hasID3v1Tag()) tags.push_back("ID3v1");
    } else if (auto* f = dynamic_cast<TagLib::Matroska::File*>(file)) {
        in.format = "MKA";
        in.codec = f->audioProperties() ? str(f->audioProperties()->codecName()) : "Matroska";
        tags.push_back("Matroska");
    } else {
        in.format = asciiUpper(extension(t.path));
        in.codec = in.format;
    }
    t.tagTypes = join(tags, ", ");
}

std::vector<Picture> readPictures(TagLib::FileRef& f) {
    std::vector<Picture> out;
    auto list = f.complexProperties("PICTURE");
    for (const auto& m : list) {
        Picture p;
        auto it = m.find("data");
        if (it == m.end()) continue;
        TagLib::ByteVector bv = it->second.toByteVector();
        p.data.assign(bv.data(), bv.size());
        if (m.contains("mimeType")) p.mime = str(m["mimeType"].toString());
        if (p.mime.empty()) p.mime = imageMime(p.data);
        if (m.contains("description")) p.description = str(m["description"].toString());
        if (m.contains("pictureType")) {
            int ty = pictureTypeFromName(str(m["pictureType"].toString()));
            p.type = ty < 0 ? 0 : ty;
        }
        out.push_back(std::move(p));
    }
    return out;
}

TagLib::List<TagLib::VariantMap> pictureList(const std::vector<Picture>& pics) {
    TagLib::List<TagLib::VariantMap> list;
    for (const auto& p : pics) {
        TagLib::VariantMap m;
        m["data"] = TagLib::ByteVector(p.data.data(), (unsigned)p.data.size());
        m["mimeType"] = tstr(p.mime.empty() ? imageMime(p.data) : p.mime);
        m["description"] = tstr(p.description);
        std::string tn = pictureTypeName(p.type);
        if (p.type == 17) tn = "Colored Fish";
        m["pictureType"] = tstr(tn);
        int w, h;
        if (imageSize(p.data, w, h)) {
            m["width"] = w;
            m["height"] = h;
        }
        list.append(m);
    }
    return list;
}

TagLib::PropertyMap propertyMap(const Fields& fields) {
    TagLib::PropertyMap pm;
    for (const auto& f : fields.list()) {
        if (f.name.empty() || f.name[0] == '_') continue;
        TagLib::StringList sl;
        for (const auto& v : f.values) sl.append(tstr(v));
        pm.insert(tstr(toTagLibName(f.name)), sl);
    }
    return pm;
}

// TagLib drops frames that only exist in ID3v2.4 when it writes ID3v2.3 (TMOO, TSOA, ...).
// Mp3tag and Picard store them as TXXX frames in 2.3: do the same so nothing is lost.
void keepV24FramesIn23(TagLib::ID3v2::Tag* tag) {
    static const std::vector<std::pair<const char*, const char*>> only24 = {
        {"TMOO", "MOOD"},        {"TSOA", "ALBUMSORT"},    {"TSOP", "ARTISTSORT"},   {"TSOT", "TITLESORT"},
        {"TSST", "DISCSUBTITLE"}, {"TDRL", "RELEASEDATE"}, {"TDEN", "ENCODINGTIME"}, {"TDTG", "TAGGINGDATE"},
        {"TPRO", "PRODUCEDNOTICE"},
    };
    for (const auto& [id, name] : only24) {
        auto frames = tag->frameListMap()[id];
        if (frames.isEmpty()) continue;
        TagLib::StringList values;
        for (auto* f : frames)
            if (auto* tf = dynamic_cast<TagLib::ID3v2::TextIdentificationFrame*>(f)) values.append(tf->fieldList());
        tag->removeFrames(id);
        if (values.isEmpty()) continue;
        auto* tx = new TagLib::ID3v2::UserTextIdentificationFrame(TagLib::String::UTF8);
        tx->setDescription(name);
        tx->setText(values);
        tag->addFrame(tx);
    }
}

void restoreTime(const std::string& path, long long mtime) {
    struct timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = time_t(mtime);
    ts[1].tv_nsec = 0;
    utimensat(AT_FDCWD, path.c_str(), ts, 0);
}

}  // namespace

const std::vector<std::string>& supportedExtensions() {
    static const std::vector<std::string> exts = [] {
        std::vector<std::string> v;
        for (const auto& e : TagLib::FileRef::defaultFileExtensions()) v.push_back(asciiLower(str(e)));
        // Tracker modules have no useful tags.
        for (const char* skip : {"it", "mod", "s3m", "xm", "module", "nst", "wow"})
            v.erase(std::remove(v.begin(), v.end(), skip), v.end());
        std::sort(v.begin(), v.end());
        return v;
    }();
    return exts;
}

bool isSupportedFile(const std::string& path) {
    std::string e = asciiLower(extension(path));
    const auto& v = supportedExtensions();
    return !e.empty() && std::binary_search(v.begin(), v.end(), e);
}

bool readTrack(const std::string& path, Track& t) {
    t = Track();
    t.path = path;
    statFile(path, t);
    TagLib::FileRef f(path.c_str(), true, TagLib::AudioProperties::Average);
    if (f.isNull() || !f.file() || !f.file()->isValid()) {
        t.error = "Cannot read file";
        t.info.format = asciiUpper(extension(path));
        return false;
    }
    TagLib::PropertyMap pm = f.properties();
    for (const auto& [k, vals] : pm) {
        std::vector<std::string> v;
        for (const auto& s : vals) v.push_back(str(s));
        t.fields.setValues(fromTagLibName(str(k)), v);
    }
    t.pictures = readPictures(f);
    readAudio(f.file(), f.audioProperties(), t);
    t.readOk = true;
    t.savedFields = t.fields;
    t.savedPictures = t.pictures;
    return true;
}

bool writeTrack(Track& t, const WriteOptions& opt, std::string& err) {
    long long oldMtime = t.mtime;
    {
        TagLib::FileRef f(t.path.c_str(), false);
        if (f.isNull() || !f.file() || !f.file()->isValid()) {
            err = "Cannot open file \"" + t.path + "\"";
            return false;
        }
        if (f.file()->readOnly()) {
            err = "File \"" + t.path + "\" is read-only";
            return false;
        }
        TagLib::PropertyMap pm = propertyMap(t.fields);
        auto version = opt.id3v2Version == 4 ? TagLib::ID3v2::v4 : TagLib::ID3v2::v3;
        bool ok;
        if (auto* mf = dynamic_cast<TagLib::MPEG::File*>(f.file())) {
            int tags = TagLib::MPEG::File::ID3v2;
            mf->ID3v2Tag(true)->setProperties(pm);
            mf->ID3v2Tag(true)->setComplexProperties("PICTURE", pictureList(t.pictures));
            if (version == TagLib::ID3v2::v3) keepV24FramesIn23(mf->ID3v2Tag());
            bool v1 = opt.id3v1 == Id3v1Mode::Write || (opt.id3v1 == Id3v1Mode::Keep && mf->hasID3v1Tag());
            if (v1) {
                mf->ID3v1Tag(true)->setProperties(pm);
                tags |= TagLib::MPEG::File::ID3v1;
            }
            if (mf->hasAPETag() && !opt.removeApeFromMp3) {
                mf->APETag(true)->setProperties(pm);
                tags |= TagLib::MPEG::File::APE;
            }
            ok = mf->save(tags, TagLib::File::StripOthers, version, TagLib::File::DoNotDuplicate);
        } else {
            f.file()->setProperties(pm);
            f.file()->setComplexProperties("PICTURE", pictureList(t.pictures));
            if (auto* wf = dynamic_cast<TagLib::RIFF::WAV::File*>(f.file())) {
                if (version == TagLib::ID3v2::v3) keepV24FramesIn23(wf->ID3v2Tag());
                ok = wf->save(TagLib::RIFF::WAV::File::AllTags, TagLib::File::StripNone, version);
            } else if (auto* af = dynamic_cast<TagLib::RIFF::AIFF::File*>(f.file())) {
                if (version == TagLib::ID3v2::v3) keepV24FramesIn23(af->tag());
                ok = af->save(version);
            } else if (auto* df = dynamic_cast<TagLib::DSF::File*>(f.file())) {
                if (version == TagLib::ID3v2::v3) keepV24FramesIn23(df->tag());
                ok = df->save(version);
            }
            else
                ok = f.save();
        }
        if (!ok) {
            err = "Cannot write file \"" + t.path + "\"";
            return false;
        }
    }
    if (opt.keepFileTime && oldMtime) restoreTime(t.path, oldMtime);
    Track fresh;
    if (readTrack(t.path, fresh)) t = std::move(fresh);
    return true;
}

bool removeTags(Track& t, const std::vector<std::string>& types, std::string& err) {
    {
        TagLib::FileRef f(t.path.c_str(), false);
        if (f.isNull() || !f.file() || !f.file()->isValid()) {
            err = "Cannot open file \"" + t.path + "\"";
            return false;
        }
        bool ok = true;
        if (auto* mf = dynamic_cast<TagLib::MPEG::File*>(f.file())) {
            int strip = 0;
            if (types.empty()) strip = TagLib::MPEG::File::AllTags;
            for (const auto& ty : types) {
                std::string u = asciiUpper(ty);
                if (u == "ID3V1") strip |= TagLib::MPEG::File::ID3v1;
                if (startsWith(u, "ID3V2")) strip |= TagLib::MPEG::File::ID3v2;
                if (startsWith(u, "APE")) strip |= TagLib::MPEG::File::APE;
            }
            ok = mf->strip(strip);
        } else if (auto* ff = dynamic_cast<TagLib::FLAC::File*>(f.file())) {
            ff->strip(TagLib::FLAC::File::AllTags);
            ff->removePictures();
            ok = ff->save();
        } else {
            f.file()->setProperties(TagLib::PropertyMap());
            f.file()->setComplexProperties("PICTURE", {});
            ok = f.save();
        }
        if (!ok) {
            err = "Cannot remove tag from \"" + t.path + "\"";
            return false;
        }
    }
    Track fresh;
    readTrack(t.path, fresh);
    t = std::move(fresh);
    return true;
}

std::vector<Track> readTracks(const std::vector<std::string>& paths, const std::function<void(size_t, size_t)>& progress,
                              const std::atomic<bool>* cancel) {
    std::vector<Track> out(paths.size());
    std::atomic<size_t> next{0}, done{0};
    unsigned n = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    if (paths.size() < 8) n = 1;
    auto work = [&] {
        for (;;) {
            if (cancel && cancel->load()) return;
            size_t i = next++;
            if (i >= paths.size()) return;
            readTrack(paths[i], out[i]);
            size_t d = ++done;
            if (progress) progress(d, paths.size());
        }
    };
    std::vector<std::thread> th;
    for (unsigned k = 1; k < n; k++) th.emplace_back(work);
    work();
    for (auto& x : th) x.join();
    if (cancel && cancel->load()) {
        out.erase(std::remove_if(out.begin(), out.end(), [](const Track& t) { return t.path.empty(); }), out.end());
    }
    return out;
}

std::vector<std::string> listAudioFiles(const std::string& dir, bool recurse) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        if (isSupportedFile(dir)) out.push_back(dir);
        return out;
    }
    auto consider = [&](const fs::directory_entry& e) {
        std::error_code ec2;
        if (e.is_regular_file(ec2) && isSupportedFile(e.path().string())) out.push_back(e.path().string());
    };
    if (recurse) {
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec))
            consider(*it);
    } else {
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec))
            consider(*it);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        std::string da = dirName(a), db = dirName(b);
        if (da != db) return naturalCompare(da, db) < 0;
        return naturalCompare(baseName(a), baseName(b)) < 0;
    });
    return out;
}

const std::vector<std::string>& standardGenres() {
    static const std::vector<std::string> g = [] {
        std::vector<std::string> v;
        for (const auto& s : TagLib::ID3v1::genreList()) v.push_back(str(s));
        std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return naturalCompare(a, b) < 0; });
        return v;
    }();
    return g;
}

}  // namespace at
