// Export (Ctrl+E) with Mp3tag-compatible .mte templates:
//   $filename(ext|name.ext, encoding)  default output name/extension and encoding (utf-8, utf-16, ansi)
//   $loop(%field%[,n]) ... $loopend()  repeats the block per distinct value (nested loops group further)
//   everything else is a format string evaluated with the first file of the current group.
#pragma once

#include <string>
#include <vector>

#include "track.hpp"

namespace at {

struct ExportTemplate {
    std::string name;      // file stem
    std::string path;
    std::string body;      // without the $filename(...) header
    std::string extension = "txt";
    std::string defaultName;  // from $filename(name.ext,...), may be empty
    std::string encoding = "utf-8";
};

bool loadExportTemplate(const std::string& path, ExportTemplate& t, std::string& err);
std::vector<ExportTemplate> listExportTemplates(const std::string& dir);

// Renders the template; outPath is used for %_filename_rel%.
std::string renderExport(const ExportTemplate& t, const std::vector<const Track*>& tracks, const std::string& outPath);
bool exportToFile(const ExportTemplate& t, const std::vector<const Track*>& tracks, const std::string& outPath,
                  bool append, bool writeBom, std::string& err);

}  // namespace at
