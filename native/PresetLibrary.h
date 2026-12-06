#pragma once
#include <juce_events/juce_events.h>
#include <memory>
#include <thread>
#include <vector>

namespace vstools {
class PresetLibrary final : public juce::ChangeBroadcaster {
public:
    enum class Kind { unspecified, instrument, effect };
    static constexpr int maxRating = 5;
    struct Metadata {
        juce::String name, category, author;
        Kind kind = Kind::unspecified;
        juce::String comments{};
        int rating = 0;
        juce::StringArray tags{};
        bool operator==(const Metadata& other) const {
            return name == other.name && category == other.category && author == other.author
                && kind == other.kind && comments == other.comments && rating == other.rating && tags == other.tags;
        }
    };
    struct Entry {
        juce::String relativePath;
        Metadata metadata;
        bool operator==(const Entry& other) const { return relativePath == other.relativePath && metadata == other.metadata; }
    };
    struct Index {
        juce::File folder;
        std::vector<Entry> entries;
        juce::String error;
        bool ready = false;
    };

    PresetLibrary();
    PresetLibrary(juce::File defaultFolder, juce::File preferenceFile);
    ~PresetLibrary() override;
    std::shared_ptr<const Index> snapshot() const;
    static juce::String displayName(juce::ZipFile&, const juce::File&);
    static juce::StringArray parseTags(const juce::String&);
    static Metadata metadataForFile(const juce::File&, const juce::File& libraryFolder);
    static juce::String chainRevision(const void* bytes, size_t size);
    static juce::Result replaceChain(const juce::File&, const juce::String& xml, const juce::String& expectedRevision);
    static juce::Result writeNew(const juce::File& target, const juce::String& xml, const juce::File& original,
                                 const Metadata* = nullptr);
    static juce::Result writeCopy(const juce::File& target, const juce::String& xml, const juce::File& original);
    void saveMetadata(juce::File, Entry expected, Metadata, std::function<void(juce::Result)>);
    void refresh();

private:
    juce::File configuredFolder() const;
    void run();
    const juce::File defaultFolder, preference;
    mutable juce::CriticalSection lock;
    std::shared_ptr<const Index> index;
    std::atomic<uint64_t> requested{1};
    std::atomic<bool> stopping{false};
    juce::WaitableEvent wake;
    std::thread worker;
    juce::ThreadPool writers{1};
};
}
