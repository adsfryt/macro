#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

enum class CompletionKind {
    Keyword,
    Type,
    Function,
    Method,
    Variable,
    Macro,
    Snippet
};

struct CompletionItem {
    std::string label;
    std::string insertText; // Supports '$0' caret placeholder and '\n'
    std::string detail;
    CompletionKind kind = CompletionKind::Keyword;
};

class ICompletionProvider {
public:
    virtual ~ICompletionProvider() = default;

    virtual std::string_view name() const = 0;
    virtual bool supportsExtension(std::string_view extLower) const = 0;
    virtual bool supportsFile(const std::filesystem::path& filePath) const {
        std::string ext = filePath.extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return supportsExtension(ext);
    }

    virtual void setFileContext(const std::filesystem::path& /*filePath*/,
                                const std::vector<std::filesystem::path>& /*includeDirs*/) {}

    // Extensible hook for user-defined project snippets
    virtual void setCustomSnippets(std::vector<CompletionItem> snippets) {
        customSnippets_ = std::move(snippets);
    }

    virtual std::vector<CompletionItem> getCompletions(const std::vector<std::u32string>& lines,
                                                       size_t row,
                                                       size_t col,
                                                       bool explicitTrigger,
                                                       std::string& outPrefix) = 0;

protected:
    std::vector<CompletionItem> customSnippets_;
};

class CompletionRegistry {
public:
    void registerProvider(std::shared_ptr<ICompletionProvider> provider) {
        providers_.push_back(std::move(provider));
    }

    std::shared_ptr<ICompletionProvider> findForFile(const std::filesystem::path& filePath) const {
        for (const auto& p : providers_) {
            if (p->supportsFile(filePath)) return p;
        }
        return nullptr;
    }

private:
    std::vector<std::shared_ptr<ICompletionProvider>> providers_;
};
