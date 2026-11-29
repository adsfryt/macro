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

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

enum class CppCompilerType {
    Gpp = 0,
    Msvc = 1
};

enum class BuildConfigType {
    Debug = 0,
    Release = 1
};

enum class EditConfigScope {
    Debug = 0,
    Release = 1,
    All = 2
};

struct DetectedCompiler {
    std::string id;
    std::string displayName;
    CppCompilerType type = CppCompilerType::Gpp;
    std::string path;       // executable path, or "wsl:g++"
    std::string vcvarsPath; // for MSVC: path to vcvars64.bat
};

struct CppConfigSettings {
    // General
    std::string outputDir;
    std::string outputName;
    std::string targetType = "Executable";      // Executable | Static Library | Shared Library
    std::string workingDir;
    std::vector<std::string> sourceFiles = { "*.cpp" };
    std::string warningLevel = "All";           // Default | All | Extra | Pedantic | None
    std::string warningsAsErrors = "No";        // No | Yes

    // Optimization
    std::string optimizationLevel = "Disabled"; // Disabled | Size | Speed | Max
    std::string inlineExpansion = "Default";    // Default | Disabled | Any Suitable
    std::string wholeProgramOpt = "No";         // No | Yes
    std::string fastMath = "No";                // No | Yes
    std::string archSimd = "Default";           // Default | Native | AVX2 | AVX512

    // Preprocessor
    std::vector<std::string> definitions;
    std::vector<std::string> undefines;

    // Include Directories
    std::vector<std::string> includeDirs;
    std::vector<std::string> forceIncludes;

    // Code Generation / Language
    std::string cppStandard = "C++20";          // Default | C++14 | C++17 | C++20 | C++23
    std::string debugInfo = "Full";             // None | Full
    std::string runtimeLibrary = "Default";     // Default | MT | MTd | MD | MDd | Static
    std::string enableExceptions = "Yes";       // Yes | No
    std::string enableRtti = "Yes";             // Yes | No
    std::string charSignedness = "Default";     // Default | Unsigned
    std::string structAlignment = "Default";    // Default | 1 | 4 | 8 | 16

    // Linker
    std::string subsystem = "Console";          // Default | Console | Windows
    std::string incrementalLink = "Default";    // Default | Yes | No
    std::string generateImportLib = "Default";  // Default | Yes | No
    std::vector<std::string> libraryDirs;
    std::vector<std::string> libraries;
    std::vector<std::string> delayLoadDlls;

    // Libraries & SDKs
    std::string autoLinkVulkan = "No";          // No | Yes
    std::string autoLinkOpenCL = "No";          // No | Yes
    std::string autoLinkOpenGL = "No";          // No | Yes
    std::string posixThreads = "No";            // No | Yes
    std::vector<std::string> runtimeDllDirs;
    std::vector<std::string> copyDlls;

    // Build Events
    std::string preBuildCommand;
    std::string postBuildCommand;

    // Command Line
    std::string extraCompilerFlags;
    std::string extraLinkerFlags;
};

struct CppProjectCompilerConfig {
    std::string selectedCompilerId; // empty => auto-pick first detected, or "custom"
    CppCompilerType customCompilerType = CppCompilerType::Gpp;
    std::string customCompilerPath;
    BuildConfigType activeConfig = BuildConfigType::Debug;
    CppConfigSettings debug;
    CppConfigSettings release;

    CppProjectCompilerConfig() {
        debug.outputDir = "build/debug";
        debug.outputName = "app.exe";
        debug.optimizationLevel = "Disabled";
        debug.debugInfo = "Full";
        debug.definitions = { "_DEBUG" };
        debug.runtimeLibrary = "Default";

        release.outputDir = "build/release";
        release.outputName = "app.exe";
        release.optimizationLevel = "Speed";
        release.debugInfo = "None";
        release.definitions = { "NDEBUG" };
        release.runtimeLibrary = "Default";
    }
};

namespace CompilerTools {

inline bool isWslPath(const std::filesystem::path& p) {
    const std::string s = TextEncoding::pathToUtf8(p);
    return s.rfind("\\\\wsl.localhost\\", 0) == 0 || s.rfind("\\\\wsl$\\", 0) == 0 ||
           s.rfind("//wsl.localhost/", 0) == 0 || s.rfind("//wsl$/", 0) == 0;
}

inline std::string getEnvVar(const wchar_t* name) {
    wchar_t* val = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&val, &len, name) == 0 && val) {
        std::string res = TextEncoding::pathToUtf8(std::filesystem::path(val));
        free(val);
        return res;
    }
    return {};
}

inline std::filesystem::path detectVulkanSdkRoot() {
    std::string env = getEnvVar(L"VULKAN_SDK");
    std::error_code ec;
    if (!env.empty()) {
        std::filesystem::path p = TextEncoding::utf8ToPath(env);
        if (std::filesystem::is_directory(p, ec)) return p;
    }
    std::filesystem::path base("C:\\VulkanSDK");
    if (std::filesystem::is_directory(base, ec)) {
        std::filesystem::path best;
        for (auto it = std::filesystem::directory_iterator(base, ec);
             it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (it->is_directory(ec)) {
                if (best.empty() || it->path().filename() > best.filename()) {
                    best = it->path();
                }
            }
        }
        return best;
    }
    return {};
}

inline std::filesystem::path detectOpenClSdkRoot() {
    const wchar_t* vars[] = { L"OCL_ROOT", L"CUDA_PATH", L"INTELOCLSDKROOT", L"AMDAPPSDKROOT" };
    std::error_code ec;
    for (const wchar_t* v : vars) {
        std::string env = getEnvVar(v);
        if (!env.empty()) {
            std::filesystem::path p = TextEncoding::utf8ToPath(env);
            if (std::filesystem::is_directory(p, ec)) return p;
        }
    }
    return {};
}

inline std::vector<DetectedCompiler> detectCppCompilers() {
    std::vector<DetectedCompiler> out;
    auto addUnique = [&](const DetectedCompiler& dc) {
        for (const auto& existing : out) {
            if (existing.id == dc.id ||
                (!dc.path.empty() && existing.path == dc.path && existing.type == dc.type)) {
                return;
            }
        }
        out.push_back(dc);
    };

    wchar_t foundPath[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"g++.exe", nullptr, MAX_PATH, foundPath, nullptr) > 0) {
        std::string p = TextEncoding::pathToUtf8(std::filesystem::path(foundPath));
        addUnique({ "g++:" + p, "g++ (PATH: " + p + ")", CppCompilerType::Gpp, p, "" });
    }

    const wchar_t* gppCandidates[] = {
        L"C:\\msys64\\ucrt64\\bin\\g++.exe",
        L"C:\\msys64\\mingw64\\bin\\g++.exe",
        L"C:\\msys64\\clang64\\bin\\g++.exe",
        L"C:\\mingw64\\bin\\g++.exe",
        L"C:\\MinGW\\bin\\g++.exe",
        L"C:\\TDM-GCC-64\\bin\\g++.exe"
    };
    for (const wchar_t* cand : gppCandidates) {
        std::error_code ec;
        if (std::filesystem::exists(cand, ec)) {
            std::string p = TextEncoding::pathToUtf8(std::filesystem::path(cand));
            addUnique({ "g++:" + p, "g++ (" + p + ")", CppCompilerType::Gpp, p, "" });
        }
    }

    const struct { const char* label; const wchar_t* vcvars; } vsCandidates[] = {
        { "MSVC (VS 2022 Community x64)", L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2022 Professional x64)", L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2022 Enterprise x64)", L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2022 BuildTools x64)", L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2019 Community x64)", L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2019 Professional x64)", L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\Professional\\VC\\Auxiliary\\Build\\vcvars64.bat" },
        { "MSVC (VS 2019 BuildTools x64)", L"C:\\Program Files (x86)\\Microsoft Visual Studio\\2019\\BuildTools\\VC\\Auxiliary\\Build\\vcvars64.bat" }
    };
    for (const auto& vs : vsCandidates) {
        std::error_code ec;
        if (std::filesystem::exists(vs.vcvars, ec)) {
            std::string vp = TextEncoding::pathToUtf8(std::filesystem::path(vs.vcvars));
            addUnique({ std::string("msvc:") + vs.label, vs.label, CppCompilerType::Msvc, "cl.exe", vp });
        }
    }
    if (SearchPathW(nullptr, L"cl.exe", nullptr, MAX_PATH, foundPath, nullptr) > 0) {
        std::string p = TextEncoding::pathToUtf8(std::filesystem::path(foundPath));
        addUnique({ "msvc:PATH", "MSVC cl.exe (PATH)", CppCompilerType::Msvc, p, "" });
    }

    if (SearchPathW(nullptr, L"wsl.exe", nullptr, MAX_PATH, foundPath, nullptr) > 0) {
        addUnique({ "g++:wsl", "g++ (WSL)", CppCompilerType::Gpp, "wsl:g++", "" });
    }

    return out;
}

inline DetectedCompiler resolveCompiler(const CppProjectCompilerConfig& cfg,
                                        const std::vector<DetectedCompiler>& detected) {
    if (cfg.selectedCompilerId == "custom") {
        DetectedCompiler dc;
        dc.id = "custom";
        dc.displayName = "Custom";
        dc.type = cfg.customCompilerType;
        dc.path = cfg.customCompilerPath.empty()
            ? (cfg.customCompilerType == CppCompilerType::Gpp ? "g++" : "cl.exe")
            : cfg.customCompilerPath;
        return dc;
    }
    if (!cfg.selectedCompilerId.empty()) {
        for (const auto& d : detected) {
            if (d.id == cfg.selectedCompilerId) return d;
        }
    }
    if (!detected.empty()) return detected.front();
    return { "g++:default", "g++", CppCompilerType::Gpp, "g++", "" };
}

inline std::string quoteShellArg(const std::string& s) {
    if (s.empty()) return "\"\"";
    bool needQuotes = false;
    for (char c : s) {
        if (c == ' ' || c == '\t' || c == '&' || c == '|' || c == '(' || c == ')') {
            needQuotes = true;
            break;
        }
    }
    if (!needQuotes) return s;
    return "\"" + s + "\"";
}

inline std::vector<std::string> expandSourcePatterns(const std::vector<std::string>& patterns,
                                                     const std::filesystem::path& projectRoot) {
    std::vector<std::string> result;
    std::error_code ec;
    auto addUnique = [&](const std::string& s) {
        if (std::find(result.begin(), result.end(), s) == result.end()) {
            result.push_back(s);
        }
    };

    for (const auto& raw : patterns) {
        if (raw.empty()) continue;
        if (raw.find('*') == std::string::npos && raw.find('?') == std::string::npos) {
            addUnique(raw);
            continue;
        }
        bool recursive = (raw.find("**") != std::string::npos);
        std::filesystem::path patPath(raw);
        std::filesystem::path baseDir = projectRoot;
        std::string extFilter;
        if (patPath.has_extension()) {
            extFilter = TextEncoding::pathToUtf8(patPath.extension());
            for (char& c : extFilter) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (patPath.has_parent_path()) {
            std::string parentStr = TextEncoding::pathToUtf8(patPath.parent_path());
            if (parentStr != "**" && parentStr.find('*') == std::string::npos) {
                baseDir = projectRoot / patPath.parent_path();
            }
        }
        if (!std::filesystem::is_directory(baseDir, ec)) continue;

        auto checkEntry = [&](const std::filesystem::directory_entry& ent) {
            if (!ent.is_regular_file(ec)) return;
            std::string e = TextEncoding::pathToUtf8(ent.path().extension());
            for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (extFilter.empty() || e == extFilter) {
                auto rel = std::filesystem::relative(ent.path(), projectRoot, ec);
                std::string relStr = ec ? TextEncoding::pathToUtf8(ent.path()) : TextEncoding::pathToUtf8(rel);
                std::replace(relStr.begin(), relStr.end(), '\\', '/');
                addUnique(relStr);
            }
        };

        if (recursive) {
            for (auto it = std::filesystem::recursive_directory_iterator(baseDir, ec);
                 it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                checkEntry(*it);
            }
        } else {
            for (auto it = std::filesystem::directory_iterator(baseDir, ec);
                 it != std::filesystem::directory_iterator(); it.increment(ec)) {
                if (ec) break;
                checkEntry(*it);
            }
        }
    }

    if (result.empty()) {
        for (auto it = std::filesystem::directory_iterator(projectRoot, ec);
             it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (it->is_regular_file(ec)) {
                std::string e = TextEncoding::pathToUtf8(it->path().extension());
                for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (e == ".cpp" || e == ".cc" || e == ".cxx") {
                    result.push_back(TextEncoding::pathToUtf8(it->path().filename()));
                }
            }
        }
    }
    return result;
}

inline void buildCppCommands(const CppProjectCompilerConfig& projCfg,
                             BuildConfigType configType,
                             const std::filesystem::path& projectRoot,
                             const std::vector<DetectedCompiler>& detected,
                             std::string& outBuildCmd,
                             std::string& outBuildAndRunCmd) {
    const CppConfigSettings& s = (configType == BuildConfigType::Debug) ? projCfg.debug : projCfg.release;
    const DetectedCompiler comp = resolveCompiler(projCfg, detected);
    const bool wsl = isWslPath(projectRoot) || comp.path == "wsl:g++";

    std::string outDir = s.outputDir.empty()
        ? (configType == BuildConfigType::Debug ? "build/debug" : "build/release")
        : s.outputDir;
    std::string outName = s.outputName;
    if (outName.empty()) {
        std::string projName = TextEncoding::pathToUtf8(projectRoot.filename());
        if (projName.empty()) projName = "app";
        if (s.targetType == "Static Library") {
            outName = (comp.type == CppCompilerType::Msvc && !wsl) ? (projName + ".lib") : ("lib" + projName + ".a");
        } else if (s.targetType == "Shared Library") {
            outName = wsl ? ("lib" + projName + ".so") : (projName + ".dll");
        } else {
            outName = wsl ? projName : (projName + ".exe");
        }
    }
    std::string outPath = outDir + "/" + outName;
    if (!wsl) {
        std::replace(outDir.begin(), outDir.end(), '/', '\\');
        std::replace(outPath.begin(), outPath.end(), '/', '\\');
    }

    // Collect effective includeDirs, libDirs, libs including SDK auto-links
    std::vector<std::string> effIncs = s.includeDirs;
    std::vector<std::string> effLibDirs = s.libraryDirs;
    std::vector<std::string> effLibs = s.libraries;

    if (s.autoLinkVulkan == "Yes") {
        if (wsl) {
            effLibs.push_back("vulkan");
        } else {
            auto vk = detectVulkanSdkRoot();
            if (!vk.empty()) {
                effIncs.push_back(TextEncoding::pathToUtf8(vk / "Include"));
                effLibDirs.push_back(TextEncoding::pathToUtf8(vk / "Lib"));
            }
            effLibs.push_back("vulkan-1");
        }
    }
    if (s.autoLinkOpenCL == "Yes") {
        if (wsl) {
            effLibs.push_back("OpenCL");
        } else {
            auto ocl = detectOpenClSdkRoot();
            if (!ocl.empty()) {
                effIncs.push_back(TextEncoding::pathToUtf8(ocl / "include"));
                std::error_code ec;
                if (std::filesystem::is_directory(ocl / "lib" / "x64", ec)) {
                    effLibDirs.push_back(TextEncoding::pathToUtf8(ocl / "lib" / "x64"));
                } else {
                    effLibDirs.push_back(TextEncoding::pathToUtf8(ocl / "lib"));
                }
            }
            effLibs.push_back("OpenCL");
        }
    }
    if (s.autoLinkOpenGL == "Yes") {
        effLibs.push_back(wsl ? "GL" : "opengl32");
    }

    const std::vector<std::string> sources = expandSourcePatterns(s.sourceFiles, projectRoot);
    std::string srcArgs;
    for (const auto& src : sources) {
        if (!srcArgs.empty()) srcArgs += ' ';
        srcArgs += quoteShellArg(src);
    }

    // Important: wrap cmd.exe `if not exist` in parentheses so `&&` runs even when outDir already exists!
    std::string prep = wsl
        ? ("mkdir -p " + quoteShellArg(outDir) + " && ")
        : ("(if not exist " + quoteShellArg(outDir) + " mkdir " + quoteShellArg(outDir) + ") && ");

    if (!s.preBuildCommand.empty()) {
        prep += s.preBuildCommand + " && ";
    }

    std::string cmd;
    if (comp.type == CppCompilerType::Gpp) {
        const std::string exe = (comp.path == "wsl:g++") ? "g++" : quoteShellArg(comp.path);
        std::string flags;

        if (s.cppStandard == "C++14") flags += " -std=c++14";
        else if (s.cppStandard == "C++17") flags += " -std=c++17";
        else if (s.cppStandard == "C++20") flags += " -std=c++20";
        else if (s.cppStandard == "C++23") flags += " -std=c++23";

        if (s.optimizationLevel == "Disabled") flags += " -O0";
        else if (s.optimizationLevel == "Size") flags += " -Os";
        else if (s.optimizationLevel == "Speed") flags += " -O2";
        else if (s.optimizationLevel == "Max") flags += " -O3";

        if (s.inlineExpansion == "Disabled") flags += " -fno-inline";
        if (s.wholeProgramOpt == "Yes") flags += " -flto";
        if (s.fastMath == "Yes") flags += " -ffast-math";
        if (s.archSimd == "Native") flags += " -march=native";
        else if (s.archSimd == "AVX2") flags += " -mavx2";
        else if (s.archSimd == "AVX512") flags += " -mavx512f";

        if (s.debugInfo == "Full") flags += " -g";

        if (s.warningLevel == "All") flags += " -Wall";
        else if (s.warningLevel == "Extra") flags += " -Wall -Wextra";
        else if (s.warningLevel == "Pedantic") flags += " -Wall -Wextra -Wpedantic";
        else if (s.warningLevel == "None") flags += " -w";
        if (s.warningsAsErrors == "Yes") flags += " -Werror";

        if (s.enableExceptions == "No") flags += " -fno-exceptions";
        if (s.enableRtti == "No") flags += " -fno-rtti";
        if (s.charSignedness == "Unsigned") flags += " -funsigned-char";
        if (s.structAlignment != "Default" && !s.structAlignment.empty()) flags += " -fpack-struct=" + s.structAlignment;
        if (s.runtimeLibrary == "Static") flags += " -static";
        if (s.posixThreads == "Yes") flags += " -pthread";

        for (const auto& d : s.definitions) {
            if (!d.empty()) flags += " -D" + quoteShellArg(d);
        }
        for (const auto& u : s.undefines) {
            if (!u.empty()) flags += " -U" + quoteShellArg(u);
        }
        for (const auto& inc : effIncs) {
            if (!inc.empty()) flags += " -I" + quoteShellArg(inc);
        }
        for (const auto& fi : s.forceIncludes) {
            if (!fi.empty()) flags += " -include " + quoteShellArg(fi);
        }
        if (!s.extraCompilerFlags.empty()) flags += " " + s.extraCompilerFlags;

        if (s.targetType == "Static Library") {
            std::string objDir = outDir + (wsl ? "/obj" : "\\obj");
            std::string objPrep = wsl
                ? ("mkdir -p " + quoteShellArg(objDir) + " && ")
                : ("(if not exist " + quoteShellArg(objDir) + " mkdir " + quoteShellArg(objDir) + ") && ");
            cmd = prep + objPrep + exe + flags + " -c " + srcArgs +
                  " && ar rcs " + quoteShellArg(outPath) + " *.o";
        } else {
            cmd = prep + exe;
            if (s.targetType == "Shared Library") cmd += " -shared -fPIC";
            cmd += flags;
            if (!srcArgs.empty()) cmd += " " + srcArgs;
            cmd += " -o " + quoteShellArg(outPath);

            if (s.targetType == "Shared Library" && s.generateImportLib == "Yes" && !wsl) {
                cmd += " -Wl,--out-implib," + quoteShellArg(outPath + ".a");
            }
            for (const auto& ld : effLibDirs) {
                if (!ld.empty()) cmd += " -L" + quoteShellArg(ld);
            }
            for (const auto& lib : effLibs) {
                if (!lib.empty()) cmd += " -l" + quoteShellArg(lib);
            }
            if (!wsl && s.targetType == "Executable") {
                if (s.subsystem == "Console") cmd += " -mconsole";
                else if (s.subsystem == "Windows") cmd += " -mwindows";
            }
            if (!s.extraLinkerFlags.empty()) cmd += " " + s.extraLinkerFlags;
        }
    } else {
        // MSVC cl.exe
        std::string vcPrep = prep;
        if (!comp.vcvarsPath.empty()) {
            vcPrep += "call " + quoteShellArg(comp.vcvarsPath) + " >nul && ";
        }
        const std::string exe = comp.path.empty() ? "cl.exe" : quoteShellArg(comp.path);
        cmd = vcPrep + exe + " /nologo";

        if (s.targetType == "Static Library") cmd += " /c";
        else if (s.targetType == "Shared Library") cmd += " /LD";

        if (s.cppStandard == "C++14") cmd += " /std:c++14";
        else if (s.cppStandard == "C++17") cmd += " /std:c++17";
        else if (s.cppStandard == "C++20") cmd += " /std:c++20";
        else if (s.cppStandard == "C++23") cmd += " /std:c++latest";

        if (s.optimizationLevel == "Disabled") cmd += " /Od";
        else if (s.optimizationLevel == "Size") cmd += " /O1";
        else if (s.optimizationLevel == "Speed") cmd += " /O2";
        else if (s.optimizationLevel == "Max") cmd += " /Ox";

        if (s.inlineExpansion == "Disabled") cmd += " /Ob0";
        else if (s.inlineExpansion == "Any Suitable") cmd += " /Ob2";
        if (s.wholeProgramOpt == "Yes") cmd += " /GL";
        if (s.fastMath == "Yes") cmd += " /fp:fast";
        if (s.archSimd == "AVX2" || s.archSimd == "Native") cmd += " /arch:AVX2";
        else if (s.archSimd == "AVX512") cmd += " /arch:AVX512";

        if (s.debugInfo == "Full") cmd += " /Zi";

        if (s.warningLevel == "All") cmd += " /W3";
        else if (s.warningLevel == "Extra") cmd += " /W4";
        else if (s.warningLevel == "Pedantic") cmd += " /Wall";
        else if (s.warningLevel == "None") cmd += " /W0";
        if (s.warningsAsErrors == "Yes") cmd += " /WX";

        if (s.enableExceptions == "Yes") cmd += " /EHsc";
        if (s.enableRtti == "No") cmd += " /GR-";
        if (s.charSignedness == "Unsigned") cmd += " /J";
        if (s.structAlignment != "Default" && !s.structAlignment.empty()) cmd += " /Zp" + s.structAlignment;

        if (s.runtimeLibrary == "MT") cmd += " /MT";
        else if (s.runtimeLibrary == "MTd") cmd += " /MTd";
        else if (s.runtimeLibrary == "MD") cmd += " /MD";
        else if (s.runtimeLibrary == "MDd") cmd += " /MDd";

        for (const auto& d : s.definitions) {
            if (!d.empty()) cmd += " /D" + quoteShellArg(d);
        }
        for (const auto& u : s.undefines) {
            if (!u.empty()) cmd += " /U" + quoteShellArg(u);
        }
        for (const auto& inc : effIncs) {
            if (!inc.empty()) cmd += " /I" + quoteShellArg(inc);
        }
        for (const auto& fi : s.forceIncludes) {
            if (!fi.empty()) cmd += " /FI" + quoteShellArg(fi);
        }
        if (!s.extraCompilerFlags.empty()) cmd += " " + s.extraCompilerFlags;
        if (!srcArgs.empty()) cmd += " " + srcArgs;

        cmd += " /Fo:" + quoteShellArg(outDir + "\\");

        if (s.targetType == "Static Library") {
            cmd += " && lib.exe /nologo /OUT:" + quoteShellArg(outPath) + " " + quoteShellArg(outDir + "\\*.obj");
        } else {
            cmd += " /Fe:" + quoteShellArg(outPath);
            std::string linkFlags;
            if (s.wholeProgramOpt == "Yes") linkFlags += " /LTCG";
            if (s.incrementalLink == "Yes") linkFlags += " /INCREMENTAL";
            else if (s.incrementalLink == "No") linkFlags += " /INCREMENTAL:NO";
            if (s.targetType == "Executable") {
                if (s.subsystem == "Console") linkFlags += " /SUBSYSTEM:CONSOLE";
                else if (s.subsystem == "Windows") linkFlags += " /SUBSYSTEM:WINDOWS";
            }
            if (s.targetType == "Shared Library" && s.generateImportLib == "Yes") {
                std::string impPath = outPath;
                size_t dot = impPath.rfind('.');
                if (dot != std::string::npos) impPath = impPath.substr(0, dot);
                impPath += ".lib";
                linkFlags += " /IMPLIB:" + quoteShellArg(impPath);
            }
            for (const auto& ld : effLibDirs) {
                if (!ld.empty()) linkFlags += " /LIBPATH:" + quoteShellArg(ld);
            }
            for (const auto& lib : effLibs) {
                if (!lib.empty()) {
                    std::string l = lib;
                    if (l.find('.') == std::string::npos) l += ".lib";
                    linkFlags += " " + quoteShellArg(l);
                }
            }
            if (!s.delayLoadDlls.empty()) {
                linkFlags += " delayimp.lib";
                for (const auto& dll : s.delayLoadDlls) {
                    if (!dll.empty()) linkFlags += " /DELAYLOAD:" + quoteShellArg(dll);
                }
            }
            if (!s.extraLinkerFlags.empty()) linkFlags += " " + s.extraLinkerFlags;
            if (!linkFlags.empty()) cmd += " /link" + linkFlags;
        }
    }

    for (const auto& dll : s.copyDlls) {
        if (dll.empty()) continue;
        if (wsl) {
            cmd += " && cp -f " + quoteShellArg(dll) + " " + quoteShellArg(outDir + "/");
        } else {
            cmd += " && copy /Y " + quoteShellArg(dll) + " " + quoteShellArg(outDir + "\\") + " >nul";
        }
    }

    if (!s.postBuildCommand.empty()) {
        cmd += " && " + s.postBuildCommand;
    }

    outBuildCmd = cmd;

    // Build & Run command
    if (s.targetType == "Executable") {
        std::string runPrefix;
        if (!s.runtimeDllDirs.empty()) {
            if (wsl) {
                std::string ldPath;
                for (const auto& d : s.runtimeDllDirs) {
                    if (!d.empty()) ldPath += (ldPath.empty() ? "" : ":") + d;
                }
                if (!ldPath.empty()) runPrefix += "LD_LIBRARY_PATH=\"" + ldPath + ":$LD_LIBRARY_PATH\" ";
            } else {
                std::string pAdd;
                for (const auto& d : s.runtimeDllDirs) {
                    if (!d.empty()) pAdd += d + ";";
                }
                if (!pAdd.empty()) runPrefix += "set \"PATH=" + pAdd + "%PATH%\" && ";
            }
        }
        std::string runTarget = wsl ? ("./" + outPath) : quoteShellArg(outPath);
        if (!s.workingDir.empty()) {
            if (wsl) {
                std::filesystem::path absOut = projectRoot / outPath;
                runTarget = "(cd " + quoteShellArg(s.workingDir) + " && " + quoteShellArg(TextEncoding::pathToUtf8(absOut)) + ")";
            } else {
                std::filesystem::path absOut = (projectRoot / outPath).lexically_normal();
                runTarget = "(pushd " + quoteShellArg(s.workingDir) + " && " +
                            quoteShellArg(TextEncoding::pathToUtf8(absOut)) + " & popd)";
            }
        }
        outBuildAndRunCmd = cmd + " && " + runPrefix + runTarget;
    } else {
        outBuildAndRunCmd = cmd;
    }
}

} // namespace CompilerTools
