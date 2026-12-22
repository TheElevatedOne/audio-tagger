// Cover art helpers: load image files, scale/convert them (gdk-pixbuf) and write them out.
#pragma once

#include <string>
#include <vector>

#include "track.hpp"

namespace at {

bool loadPictureFile(const std::string& path, Picture& p, std::string& err);
std::string pictureExtension(const Picture& p);  // "jpg", "png", ...
bool savePictureFile(const Picture& p, const std::string& pathWithoutExt, std::string& written, std::string& err);

enum class CoverScale { Proportional = 0, CropToSquare = 1, ScaleToSquare = 2 };
// Scales down to maxSize (pixels) and re-encodes. format: "" = keep, "jpeg", "png". quality 1..100.
bool adjustPicture(Picture& p, int maxSize, CoverScale scale, const std::string& format, int quality, std::string& err);

// Finds an image in dir matching a name with wildcards ("folder.jpg", "*.jpg", "cover.*"), case-insensitive.
std::string findImage(const std::string& dir, const std::string& pattern);

}  // namespace at
