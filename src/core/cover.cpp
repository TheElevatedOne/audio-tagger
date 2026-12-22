#include "cover.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>

#include <algorithm>
#include <filesystem>

#include "textutil.hpp"

namespace at {

bool loadPictureFile(const std::string& path, Picture& p, std::string& err) {
    std::string data;
    if (!readFile(path, data) || data.empty()) {
        err = "Cannot read image \"" + path + "\"";
        return false;
    }
    p.data = std::move(data);
    p.mime = imageMime(p.data);
    return true;
}

std::string pictureExtension(const Picture& p) {
    std::string m = p.mime.empty() ? imageMime(p.data) : p.mime;
    if (m == "image/png") return "png";
    if (m == "image/gif") return "gif";
    if (m == "image/bmp") return "bmp";
    if (m == "image/webp") return "webp";
    return "jpg";
}

bool savePictureFile(const Picture& p, const std::string& pathWithoutExt, std::string& written, std::string& err) {
    written = pathWithoutExt + "." + pictureExtension(p);
    std::string dir = dirName(written);
    if (!isDirectory(dir)) makeDirs(dir);
    if (!writeFile(written, p.data)) {
        err = "Cannot write \"" + written + "\"";
        return false;
    }
    return true;
}

bool adjustPicture(Picture& p, int maxSize, CoverScale scale, const std::string& format, int quality, std::string& err) {
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
    GError* ge = nullptr;
    gdk_pixbuf_loader_write(loader, reinterpret_cast<const guchar*>(p.data.data()), p.data.size(), &ge);
    gdk_pixbuf_loader_close(loader, ge ? nullptr : &ge);
    if (ge) {
        err = ge->message;
        g_error_free(ge);
        g_object_unref(loader);
        return false;
    }
    GdkPixbuf* src = gdk_pixbuf_loader_get_pixbuf(loader);
    if (!src) {
        err = "Unsupported image";
        g_object_unref(loader);
        return false;
    }
    g_object_ref(src);
    g_object_unref(loader);
    int w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
    GdkPixbuf* img = src;
    if (scale == CoverScale::CropToSquare && w != h) {
        int s = std::min(w, h);
        img = gdk_pixbuf_new_subpixbuf(src, (w - s) / 2, (h - s) / 2, s, s);
        w = h = s;
    }
    int nw = w, nh = h;
    if (maxSize > 0 && (w > maxSize || h > maxSize)) {
        if (scale == CoverScale::ScaleToSquare) {
            nw = nh = maxSize;
        } else if (w >= h) {
            nw = maxSize;
            nh = std::max(1, int(double(h) * maxSize / w + 0.5));
        } else {
            nh = maxSize;
            nw = std::max(1, int(double(w) * maxSize / h + 0.5));
        }
    } else if (scale == CoverScale::ScaleToSquare && w != h) {
        nw = nh = std::max(w, h);
    }
    GdkPixbuf* out = (nw != w || nh != h) ? gdk_pixbuf_scale_simple(img, nw, nh, GDK_INTERP_HYPER) : GDK_PIXBUF(g_object_ref(img));
    std::string fmt = format;
    if (fmt.empty()) fmt = p.mime == "image/png" ? "png" : "jpeg";
    gchar* buf = nullptr;
    gsize len = 0;
    bool ok;
    if (fmt == "png") {
        ok = gdk_pixbuf_save_to_buffer(out, &buf, &len, "png", &ge, nullptr);
    } else {
        std::string q = std::to_string(std::clamp(quality, 1, 100));
        GdkPixbuf* flat = out;
        if (gdk_pixbuf_get_has_alpha(out)) {
            // JPEG has no alpha: flatten onto white.
            flat = gdk_pixbuf_composite_color_simple(out, nw, nh, GDK_INTERP_NEAREST, 255, 8, 0xffffffu, 0xffffffu);
        }
        ok = gdk_pixbuf_save_to_buffer(flat, &buf, &len, "jpeg", &ge, "quality", q.c_str(), nullptr);
        if (flat != out) g_object_unref(flat);
    }
    if (img != src) g_object_unref(img);
    g_object_unref(src);
    g_object_unref(out);
    if (!ok) {
        err = ge ? ge->message : "Cannot encode image";
        if (ge) g_error_free(ge);
        return false;
    }
    p.data.assign(buf, len);
    g_free(buf);
    p.mime = fmt == "png" ? "image/png" : "image/jpeg";
    return true;
}

std::string findImage(const std::string& dir, const std::string& pattern) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string direct = joinPath(dir, pattern);
    if (pattern.find_first_of("*?") == std::string::npos && fileExists(direct)) return direct;
    // Patterns may contain sub directories: "scans/front.*"
    std::string pdir = dirName(direct), pname = caseFold(baseName(direct));
    std::vector<std::string> hits;
    for (fs::directory_iterator it(pdir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string n = it->path().filename().string();
        if (!it->is_regular_file(ec)) continue;
        if (g_pattern_match_simple(pname.c_str(), caseFold(n).c_str())) hits.push_back(it->path().string());
    }
    if (hits.empty()) return "";
    std::sort(hits.begin(), hits.end(), [](const std::string& a, const std::string& b) { return naturalCompare(a, b) < 0; });
    // Prefer real images when the pattern is "folder.*".
    for (const auto& h : hits) {
        std::string e = asciiLower(extension(h));
        if (e == "jpg" || e == "jpeg" || e == "png" || e == "gif" || e == "bmp" || e == "webp") return h;
    }
    return "";
}

}  // namespace at
