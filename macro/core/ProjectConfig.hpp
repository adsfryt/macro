#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef APIENTRY
#undef APIENTRY
#endif
#include <windows.h>

#include "core/FontAtlas.hpp"
#include "core/CompilerConfig.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

struct ScriptEntry {
    std::string name;
    std::string extensions; // empty => general script (not bound to file type)
    std::string command;
    bool isPrimary = false;

    bool isGeneral() const {
        for (char c : extensions) {
            if (!std::isspace(static_cast<unsigned char>(c)) && c != ',') return false;
        }
        return true;
    }
};

struct AppSettings {
    static constexpr size_t kMaxRecentProjects = 10;
    std::vector<ScriptEntry> scripts;
    CppProjectCompilerConfig cppCompiler;
    std::string activeBuildLanguage = "C++";
    std::vector<std::string> recentProjects;
};

namespace ProjectConfig {

inline std::filesystem::path globalSettingsPath() {
    wchar_t* prof = nullptr;
    size_t len = 0;
    std::filesystem::path base;
    if (_wdupenv_s(&prof, &len, L"USERPROFILE") == 0 && prof) {
        base = std::filesystem::path(prof);
        free(prof);
    } else {
        base = std::filesystem::current_path();
    }
    return base / ".macro" / "settings.json";
}

inline std::filesystem::path projectMetaDir(const std::filesystem::path& projectRoot) {
    return projectRoot / ".macro_project";
}

inline std::filesystem::path projectSettingsPath(const std::filesystem::path& projectRoot) {
    return projectMetaDir(projectRoot) / "settings.json";
}

inline bool isProjectDir(const std::filesystem::path& dir) {
    std::error_code ec;
    return std::filesystem::is_directory(projectMetaDir(dir), ec);
}

inline std::string escapeJson(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

inline void serializeStringArray(std::ostringstream& ss, const char* indent, const char* key, const std::vector<std::string>& arr, bool trailingComma) {
    ss << indent << "\"" << key << "\": [";
    for (size_t i = 0; i < arr.size(); ++i) {
        if (i > 0) ss << ", ";
        ss << "\"" << escapeJson(arr[i]) << "\"";
    }
    ss << "]" << (trailingComma ? "," : "") << "\n";
}

inline void serializeCppConfigSettings(std::ostringstream& ss, const char* indent, const CppConfigSettings& c) {
    ss << indent << "\"outputDir\": \"" << escapeJson(c.outputDir) << "\",\n"
       << indent << "\"outputName\": \"" << escapeJson(c.outputName) << "\",\n"
       << indent << "\"targetType\": \"" << escapeJson(c.targetType) << "\",\n"
       << indent << "\"workingDir\": \"" << escapeJson(c.workingDir) << "\",\n";
    serializeStringArray(ss, indent, "sourceFiles", c.sourceFiles, true);
    ss << indent << "\"warningLevel\": \"" << escapeJson(c.warningLevel) << "\",\n"
       << indent << "\"warningsAsErrors\": \"" << escapeJson(c.warningsAsErrors) << "\",\n"
       << indent << "\"optimizationLevel\": \"" << escapeJson(c.optimizationLevel) << "\",\n"
       << indent << "\"inlineExpansion\": \"" << escapeJson(c.inlineExpansion) << "\",\n"
       << indent << "\"wholeProgramOpt\": \"" << escapeJson(c.wholeProgramOpt) << "\",\n"
       << indent << "\"fastMath\": \"" << escapeJson(c.fastMath) << "\",\n"
       << indent << "\"archSimd\": \"" << escapeJson(c.archSimd) << "\",\n";
    serializeStringArray(ss, indent, "definitions", c.definitions, true);
    serializeStringArray(ss, indent, "undefines", c.undefines, true);
    serializeStringArray(ss, indent, "includeDirs", c.includeDirs, true);
    serializeStringArray(ss, indent, "forceIncludes", c.forceIncludes, true);
    ss << indent << "\"cppStandard\": \"" << escapeJson(c.cppStandard) << "\",\n"
       << indent << "\"debugInfo\": \"" << escapeJson(c.debugInfo) << "\",\n"
       << indent << "\"runtimeLibrary\": \"" << escapeJson(c.runtimeLibrary) << "\",\n"
       << indent << "\"enableExceptions\": \"" << escapeJson(c.enableExceptions) << "\",\n"
       << indent << "\"enableRtti\": \"" << escapeJson(c.enableRtti) << "\",\n"
       << indent << "\"charSignedness\": \"" << escapeJson(c.charSignedness) << "\",\n"
       << indent << "\"structAlignment\": \"" << escapeJson(c.structAlignment) << "\",\n"
       << indent << "\"subsystem\": \"" << escapeJson(c.subsystem) << "\",\n"
       << indent << "\"incrementalLink\": \"" << escapeJson(c.incrementalLink) << "\",\n"
       << indent << "\"generateImportLib\": \"" << escapeJson(c.generateImportLib) << "\",\n";
    serializeStringArray(ss, indent, "libraryDirs", c.libraryDirs, true);
    serializeStringArray(ss, indent, "libraries", c.libraries, true);
    serializeStringArray(ss, indent, "delayLoadDlls", c.delayLoadDlls, true);
    ss << indent << "\"autoLinkVulkan\": \"" << escapeJson(c.autoLinkVulkan) << "\",\n"
       << indent << "\"autoLinkOpenCL\": \"" << escapeJson(c.autoLinkOpenCL) << "\",\n"
       << indent << "\"autoLinkOpenGL\": \"" << escapeJson(c.autoLinkOpenGL) << "\",\n"
       << indent << "\"posixThreads\": \"" << escapeJson(c.posixThreads) << "\",\n";
    serializeStringArray(ss, indent, "runtimeDllDirs", c.runtimeDllDirs, true);
    serializeStringArray(ss, indent, "copyDlls", c.copyDlls, true);
    ss << indent << "\"preBuildCommand\": \"" << escapeJson(c.preBuildCommand) << "\",\n"
       << indent << "\"postBuildCommand\": \"" << escapeJson(c.postBuildCommand) << "\",\n"
       << indent << "\"extraCompilerFlags\": \"" << escapeJson(c.extraCompilerFlags) << "\",\n"
       << indent << "\"extraLinkerFlags\": \"" << escapeJson(c.extraLinkerFlags) << "\"\n";
}

inline std::string serializeSettings(const AppSettings& cfg) {
    std::ostringstream ss;
    ss << "{\n  \"scripts\": [\n";
    for (size_t i = 0; i < cfg.scripts.size(); ++i) {
        const auto& s = cfg.scripts[i];
        ss << "    {\n"
           << "      \"name\": \"" << escapeJson(s.name) << "\",\n"
           << "      \"extensions\": \"" << escapeJson(s.extensions) << "\",\n"
           << "      \"command\": \"" << escapeJson(s.command) << "\",\n"
           << "      \"isPrimary\": " << (s.isPrimary ? "true" : "false") << "\n"
           << "    }" << (i + 1 < cfg.scripts.size() ? "," : "") << "\n";
    }
    ss << "  ],\n"
       << "  \"activeBuildLanguage\": \"" << escapeJson(cfg.activeBuildLanguage) << "\",\n";
    serializeStringArray(ss, "  ", "recentProjects", cfg.recentProjects, true);
    ss << "  \"cppCompiler\": {\n"
       << "    \"selectedCompilerId\": \"" << escapeJson(cfg.cppCompiler.selectedCompilerId) << "\",\n"
       << "    \"customCompilerType\": \"" << (cfg.cppCompiler.customCompilerType == CppCompilerType::Msvc ? "msvc" : "g++") << "\",\n"
       << "    \"customCompilerPath\": \"" << escapeJson(cfg.cppCompiler.customCompilerPath) << "\",\n"
       << "    \"activeConfig\": \"" << (cfg.cppCompiler.activeConfig == BuildConfigType::Release ? "release" : "debug") << "\",\n"
       << "    \"debug\": {\n";
    serializeCppConfigSettings(ss, "      ", cfg.cppCompiler.debug);
    ss << "    },\n"
       << "    \"release\": {\n";
    serializeCppConfigSettings(ss, "      ", cfg.cppCompiler.release);
    ss << "    }\n"
       << "  }\n"
       << "}\n";
    return ss.str();
}

inline std::string parseJsonString(std::string_view src, size_t& pos) {
    std::string out;
    if (pos >= src.size() || src[pos] != '"') return out;
    ++pos;
    while (pos < src.size()) {
        char c = src[pos++];
        if (c == '"') break;
        if (c == '\\' && pos < src.size()) {
            char e = src[pos++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') out.push_back('\r');
            else if (e == 't') out.push_back('\t');
            else out.push_back(e);
        } else {
            out.push_back(c);
        }
    }
    return out;
}

inline std::vector<std::string> parseJsonStringArray(std::string_view src, size_t& pos) {
    std::vector<std::string> out;
    if (pos >= src.size() || src[pos] != '[') return out;
    ++pos;
    while (pos < src.size()) {
        while (pos < src.size() && (std::isspace(static_cast<unsigned char>(src[pos])) || src[pos] == ',')) ++pos;
        if (pos >= src.size() || src[pos] == ']') {
            if (pos < src.size()) ++pos;
            break;
        }
        if (src[pos] == '"') {
            out.push_back(parseJsonString(src, pos));
        } else {
            ++pos;
        }
    }
    return out;
}

inline void parseCppConfigObject(std::string_view src, size_t& pos, CppConfigSettings& c) {
    if (pos >= src.size() || src[pos] != '{') return;
    ++pos;
    while (pos < src.size()) {
        while (pos < src.size() && (std::isspace(static_cast<unsigned char>(src[pos])) || src[pos] == ',')) ++pos;
        if (pos >= src.size() || src[pos] == '}') {
            if (pos < src.size()) ++pos;
            break;
        }
        if (src[pos] == '"') {
            const std::string key = parseJsonString(src, pos);
            const size_t colon = src.find(':', pos);
            if (colon == std::string_view::npos) break;
            pos = colon + 1;
            while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) ++pos;
            if (pos < src.size() && src[pos] == '"') {
                const std::string val = parseJsonString(src, pos);
                if (key == "outputDir") c.outputDir = val;
                else if (key == "outputName") c.outputName = val;
                else if (key == "targetType") c.targetType = val;
                else if (key == "workingDir") c.workingDir = val;
                else if (key == "warningLevel") c.warningLevel = val;
                else if (key == "warningsAsErrors") c.warningsAsErrors = val;
                else if (key == "optimizationLevel") c.optimizationLevel = val;
                else if (key == "inlineExpansion") c.inlineExpansion = val;
                else if (key == "wholeProgramOpt") c.wholeProgramOpt = val;
                else if (key == "fastMath") c.fastMath = val;
                else if (key == "archSimd") c.archSimd = val;
                else if (key == "cppStandard") c.cppStandard = val;
                else if (key == "debugInfo") c.debugInfo = val;
                else if (key == "runtimeLibrary") c.runtimeLibrary = val;
                else if (key == "enableExceptions") c.enableExceptions = val;
                else if (key == "enableRtti") c.enableRtti = val;
                else if (key == "charSignedness") c.charSignedness = val;
                else if (key == "structAlignment") c.structAlignment = val;
                else if (key == "subsystem") c.subsystem = val;
                else if (key == "incrementalLink") c.incrementalLink = val;
                else if (key == "generateImportLib") c.generateImportLib = val;
                else if (key == "autoLinkVulkan") c.autoLinkVulkan = val;
                else if (key == "autoLinkOpenCL") c.autoLinkOpenCL = val;
                else if (key == "autoLinkOpenGL") c.autoLinkOpenGL = val;
                else if (key == "posixThreads") c.posixThreads = val;
                else if (key == "preBuildCommand") c.preBuildCommand = val;
                else if (key == "postBuildCommand") c.postBuildCommand = val;
                else if (key == "extraCompilerFlags") c.extraCompilerFlags = val;
                else if (key == "extraLinkerFlags") c.extraLinkerFlags = val;
            } else if (pos < src.size() && src[pos] == '[') {
                auto arr = parseJsonStringArray(src, pos);
                if (key == "sourceFiles") c.sourceFiles = std::move(arr);
                else if (key == "definitions") c.definitions = std::move(arr);
                else if (key == "undefines") c.undefines = std::move(arr);
                else if (key == "includeDirs") c.includeDirs = std::move(arr);
                else if (key == "forceIncludes") c.forceIncludes = std::move(arr);
                else if (key == "libraryDirs") c.libraryDirs = std::move(arr);
                else if (key == "libraries") c.libraries = std::move(arr);
                else if (key == "delayLoadDlls") c.delayLoadDlls = std::move(arr);
                else if (key == "runtimeDllDirs") c.runtimeDllDirs = std::move(arr);
                else if (key == "copyDlls") c.copyDlls = std::move(arr);
            } else {
                while (pos < src.size() && src[pos] != ',' && src[pos] != '}') ++pos;
            }
        } else {
            ++pos;
        }
    }
}

inline void parseCppCompilerSection(std::string_view json, CppProjectCompilerConfig& cc) {
    size_t pos = json.find("\"cppCompiler\"");
    if (pos == std::string_view::npos) return;
    pos = json.find('{', pos);
    if (pos == std::string_view::npos) return;
    ++pos;
    while (pos < json.size()) {
        while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ',')) ++pos;
        if (pos >= json.size() || json[pos] == '}') {
            if (pos < json.size()) ++pos;
            break;
        }
        if (json[pos] == '"') {
            const std::string key = parseJsonString(json, pos);
            const size_t colon = json.find(':', pos);
            if (colon == std::string_view::npos) break;
            pos = colon + 1;
            while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
            if (pos < json.size() && json[pos] == '"') {
                const std::string val = parseJsonString(json, pos);
                if (key == "selectedCompilerId") cc.selectedCompilerId = val;
                else if (key == "customCompilerType") cc.customCompilerType = (val == "msvc") ? CppCompilerType::Msvc : CppCompilerType::Gpp;
                else if (key == "customCompilerPath") cc.customCompilerPath = val;
                else if (key == "activeConfig") cc.activeConfig = (val == "release") ? BuildConfigType::Release : BuildConfigType::Debug;
            } else if (pos < json.size() && json[pos] == '{') {
                if (key == "debug") parseCppConfigObject(json, pos, cc.debug);
                else if (key == "release") parseCppConfigObject(json, pos, cc.release);
                else {
                    int depth = 1;
                    ++pos;
                    while (pos < json.size() && depth > 0) {
                        if (json[pos] == '{') ++depth;
                        else if (json[pos] == '}') --depth;
                        ++pos;
                    }
                }
            } else {
                while (pos < json.size() && json[pos] != ',' && json[pos] != '}') ++pos;
            }
        } else {
            ++pos;
        }
    }
}

inline AppSettings deserializeSettings(std::string_view json) {
    AppSettings cfg;
    parseCppCompilerSection(json, cfg.cppCompiler);
    if (size_t langPos = json.find("\"activeBuildLanguage\""); langPos != std::string_view::npos) {
        size_t colon = json.find(':', langPos);
        if (colon != std::string_view::npos) {
            size_t q = json.find('"', colon + 1);
            if (q != std::string_view::npos) {
                std::string val = parseJsonString(json, q);
                if (!val.empty()) cfg.activeBuildLanguage = std::move(val);
            }
        }
    }
    if (size_t recPos = json.find("\"recentProjects\""); recPos != std::string_view::npos) {
        size_t arr = json.find('[', recPos);
        if (arr != std::string_view::npos) {
            cfg.recentProjects = parseJsonStringArray(json, arr);
        }
    }
    size_t pos = json.find("\"scripts\"");
    if (pos == std::string_view::npos) return cfg;
    pos = json.find('[', pos);
    if (pos == std::string_view::npos) return cfg;
    ++pos;

    while (pos < json.size()) {
        const size_t objStart = json.find('{', pos);
        const size_t arrEnd = json.find(']', pos);
        if (objStart == std::string_view::npos || (arrEnd != std::string_view::npos && arrEnd < objStart)) {
            break;
        }
        pos = objStart + 1;
        ScriptEntry entry{};
        while (pos < json.size()) {
            while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ',')) ++pos;
            if (pos >= json.size() || json[pos] == '}') {
                if (pos < json.size()) ++pos;
                break;
            }
            if (json[pos] == '"') {
                const std::string key = parseJsonString(json, pos);
                const size_t colon = json.find(':', pos);
                if (colon == std::string_view::npos) break;
                pos = colon + 1;
                while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
                if (pos < json.size() && json[pos] == '"') {
                    const std::string val = parseJsonString(json, pos);
                    if (key == "name") entry.name = val;
                    else if (key == "extensions") entry.extensions = val;
                    else if (key == "command") entry.command = val;
                } else {
                    const size_t valStart = pos;
                    while (pos < json.size() && !std::isspace(static_cast<unsigned char>(json[pos])) &&
                           json[pos] != ',' && json[pos] != '}') {
                        ++pos;
                    }
                    const std::string_view tok = json.substr(valStart, pos - valStart);
                    if (key == "isPrimary") entry.isPrimary = (tok == "true");
                }
            } else {
                ++pos;
            }
        }
        if (!entry.isGeneral()) entry.isPrimary = false;
        cfg.scripts.push_back(std::move(entry));
    }
    return cfg;
}

inline AppSettings loadSettings(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto sz = in.tellg();
    in.seekg(0, std::ios::beg);
    std::string raw(static_cast<size_t>(sz), '\0');
    if (!raw.empty()) in.read(raw.data(), sz);
    return deserializeSettings(raw);
}

inline bool saveSettings(const std::filesystem::path& path, const AppSettings& cfg) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string data = serializeSettings(cfg);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return true;
}

inline void addRecentProject(AppSettings& globalCfg, const std::filesystem::path& projectRoot) {
    if (projectRoot.empty()) return;
    std::string norm = TextEncoding::pathToUtf8(projectRoot.lexically_normal());
    while (norm.size() > 3 && (norm.back() == '\\' || norm.back() == '/')) norm.pop_back();
    auto eqInsensitive = [](std::string a, std::string b) {
        for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return a == b;
    };
    globalCfg.recentProjects.erase(
        std::remove_if(globalCfg.recentProjects.begin(), globalCfg.recentProjects.end(),
                       [&](const std::string& p) { return eqInsensitive(p, norm); }),
        globalCfg.recentProjects.end());
    globalCfg.recentProjects.insert(globalCfg.recentProjects.begin(), norm);
    if (globalCfg.recentProjects.size() > AppSettings::kMaxRecentProjects) {
        globalCfg.recentProjects.resize(AppSettings::kMaxRecentProjects);
    }
}

inline bool createProject(const std::filesystem::path& projectRoot, const AppSettings& globalToInherit) {
    std::error_code ec;
    const auto meta = projectMetaDir(projectRoot);
    std::filesystem::create_directories(meta, ec);
    if (ec) return false;
    SetFileAttributesW(meta.c_str(), FILE_ATTRIBUTE_HIDDEN);
    AppSettings inherited = globalToInherit;
    inherited.recentProjects.clear();
    return saveSettings(projectSettingsPath(projectRoot), inherited);
}

inline bool matchesExtension(const ScriptEntry& s, const std::filesystem::path& filePath) {
    if (s.isGeneral() || filePath.empty()) return false;
    std::string ext = TextEncoding::pathToUtf8(filePath.extension());
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext.empty()) return false;

    std::string cur;
    auto checkToken = [&](std::string tok) {
        if (tok.empty()) return false;
        for (char& c : tok) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (tok.front() != '.') tok.insert(tok.begin(), '.');
        return tok == ext;
    };

    for (char c : s.extensions) {
        if (c == ',' || c == ';' || std::isspace(static_cast<unsigned char>(c))) {
            if (checkToken(cur)) return true;
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    return checkToken(cur);
}

inline std::string expandScriptCommand(const ScriptEntry& s,
                                       const std::filesystem::path& filePath,
                                       const std::filesystem::path& projectRoot) {
    // General scripts cannot use file-specific template parameters
    if (s.isGeneral() || filePath.empty()) {
        return s.command;
    }

    auto replaceAll = [](std::string str, std::string_view from, std::string_view to) {
        size_t pos = 0;
        while ((pos = str.find(from, pos)) != std::string::npos) {
            str.replace(pos, from.size(), to);
            pos += to.size();
        }
        return str;
    };

    std::string cmd = s.command;
    cmd = replaceAll(cmd, "{file}", TextEncoding::pathToUtf8(filePath));
    cmd = replaceAll(cmd, "{filename}", TextEncoding::pathToUtf8(filePath.filename()));
    cmd = replaceAll(cmd, "{name}", TextEncoding::pathToUtf8(filePath.stem()));
    cmd = replaceAll(cmd, "{ext}", TextEncoding::pathToUtf8(filePath.extension()));
    cmd = replaceAll(cmd, "{dir}", TextEncoding::pathToUtf8(filePath.parent_path()));
    cmd = replaceAll(cmd, "{project}", TextEncoding::pathToUtf8(projectRoot));
    return cmd;
}

} // namespace ProjectConfig
