#include "PresetLibrary.h"
#include "RigLoomPaths.h"
#include <juce_cryptography/juce_cryptography.h>
#include <filesystem>
#include <map>
#include <optional>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace vstools {
using namespace juce;
namespace fs = std::filesystem;

namespace {
using Metadata = PresetLibrary::Metadata;
using Kind = PresetLibrary::Kind;
constexpr auto metadataPath = "preset.json";
constexpr int maxMetadataBytes = 16 * 1024;
constexpr int maxChainBytes = 64 * 1024 * 1024;

var readMetadata(ZipFile& zip) {
    const auto* entry = zip.getEntry(metadataPath);
    if (!entry || entry->uncompressedSize <= 0 || entry->uncompressedSize > maxMetadataBytes) return {};
    std::unique_ptr<InputStream> stream(zip.createStreamForEntry(*entry));
    MemoryBlock bytes;
    if (!stream || stream->readIntoMemoryBlock(bytes, (ssize_t) entry->uncompressedSize) != (size_t) entry->uncompressedSize) return {};
    return JSON::parse(String::fromUTF8(static_cast<const char*>(bytes.getData()), (int) bytes.getSize()));
}

String field(const var& json, const char* key) {
    const auto& value = json[key];
    return value.isString() ? value.toString().trim() : String{};
}

StringArray normalizedTags(StringArray tags) {
    tags.trim();
    tags.removeEmptyStrings();
    tags.removeDuplicates(true);
    return tags;
}

Metadata fieldsFor(const var& json, const String& relativePath) {
    Metadata metadata;
    metadata.name = field(json, "name");
    const auto separator = relativePath.indexOfAnyOf("\\/");
    if (metadata.name.isEmpty()) metadata.name = relativePath.replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false).dropLastCharacters(6);
    metadata.category = json.hasProperty("category") ? field(json, "category") : separator < 0 ? String{} : relativePath.substring(0, separator);
    metadata.author = field(json, "author");
    const auto& comments = json["comments"];
    if (comments.isString()) metadata.comments = comments.toString();
    const auto& rating = json["rating"];
    if (rating.isInt() || rating.isInt64()) {
        const auto value = (int64) rating;
        if (value >= 1 && value <= PresetLibrary::maxRating) metadata.rating = (int) value;
    }
    if (const auto* tags = json["tags"].getArray()) {
        for (const auto& tag : *tags) if (tag.isString()) metadata.tags.add(tag.toString());
        metadata.tags = normalizedTags(std::move(metadata.tags));
    }
    const auto type = field(json, "type");
    if (type == "instrument") metadata.kind = Kind::instrument;
    if (type == "effect") metadata.kind = Kind::effect;
    return metadata;
}

Result addMetadata(ZipFile::Builder& zip, const Metadata& metadata, var json = {}) {
    if (metadata.rating < 0 || metadata.rating > PresetLibrary::maxRating)
        return Result::fail("Choose a rating from one to five stars or clear it.");
    if (!json.isObject()) json = new DynamicObject();
    auto& object = *json.getDynamicObject();
    object.setProperty("name", metadata.name);
    object.setProperty("category", metadata.category);
    object.setProperty("author", metadata.author);
    object.setProperty("type", metadata.kind == Kind::instrument ? "instrument" : metadata.kind == Kind::effect ? "effect" : "");
    if (metadata.comments.isEmpty()) object.removeProperty("comments");
    else object.setProperty("comments", metadata.comments);
    if (metadata.rating > 0) object.setProperty("rating", metadata.rating);
    else object.removeProperty("rating");
    if (metadata.tags.isEmpty()) object.removeProperty("tags");
    else {
        Array<var> tags;
        for (const auto& tag : metadata.tags) tags.add(tag);
        object.setProperty("tags", tags);
    }
    const auto text = JSON::toString(json, true);
    const auto size = text.getNumBytesAsUTF8();
    if (size > maxMetadataBytes) return Result::fail("Preset info is too long. Shorten it and try again.");
    zip.addEntry(new MemoryInputStream(text.toRawUTF8(), size, true), 6, metadataPath, Time::getCurrentTime());
    return Result::ok();
}

Result writeArchive(ZipFile::Builder& zip, const File& staging) {
    auto stream = staging.createOutputStream();
    if (!stream || !zip.writeToStream(*stream, nullptr))
        return Result::fail("Could not write the preset. Check folder permissions and available disk space.");
    stream->flush();
    return stream->getStatus();
}

class ArchiveEntryStream final : public InputStream {
public:
    ArchiveEntryStream(std::unique_ptr<InputStream> stream, int64 length) : input(std::move(stream)), size(length) {}
    int64 getTotalLength() override { return size; }
    int64 getPosition() override { return input->getPosition(); }
    bool setPosition(int64 position) override { return input->setPosition(position); }
    bool isExhausted() override { return getPosition() >= size; }
    int read(void* data, int bytes) override {
        const auto remaining = size - getPosition();
        if (remaining <= 0) return 0;
        const int read = input->read(data, (int) jmin<int64>(remaining, bytes));
        // A truncated entry must fail the builder instead of returning zero before its declared end.
        return read > 0 ? read : -1;
    }
private:
    std::unique_ptr<InputStream> input;
    const int64 size;
};

struct FileStamp {
    DWORD writeLow, writeHigh, sizeLow, sizeHigh, createdLow, createdHigh;
    bool operator==(const FileStamp& other) const {
        return std::tie(writeLow, writeHigh, sizeLow, sizeHigh, createdLow, createdHigh)
            == std::tie(other.writeLow, other.writeHigh, other.sizeLow, other.sizeHigh, other.createdLow, other.createdHigh);
    }
};

// Storage.Save uses the same mutex when it replaces a snapshot from Edit Mode.
struct PresetWriteLock {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\RigLoom.PresetWrite");
    DWORD state = mutex ? WaitForSingleObject(mutex, 10000) : WAIT_FAILED;
    bool acquired() const { return state == WAIT_OBJECT_0 || state == WAIT_ABANDONED; }
    ~PresetWriteLock() {
        if (acquired()) ReleaseMutex(mutex);
        if (mutex) CloseHandle(mutex);
    }
};

std::optional<FileStamp> fileStamp(const File& file) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.getFullPathName().toWideCharPointer(), GetFileExInfoStandard, &data)) return {};
    return FileStamp{data.ftLastWriteTime.dwLowDateTime, data.ftLastWriteTime.dwHighDateTime,
                     data.nFileSizeLow, data.nFileSizeHigh, data.ftCreationTime.dwLowDateTime, data.ftCreationTime.dwHighDateTime};
}

Result publishReplacement(const File& staging, const File& file, const std::optional<FileStamp>& before,
                          const Result& conflict, const Result& failure) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!(fileStamp(file) == before)) return conflict;
        if (MoveFileExW(staging.getFullPathName().toWideCharPointer(), file.getFullPathName().toWideCharPointer(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return Result::ok();
        const auto error = GetLastError();
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED) break;
        Thread::sleep(25);
    }
    return failure;
}

Result replaceMetadata(const File& file, const PresetLibrary::Entry& expected, const Metadata& metadata) {
    PresetWriteLock lock;
    if (!lock.acquired()) return Result::fail("The preset is being saved. Try again in a moment.");
    const auto before = fileStamp(file);
    const auto conflict = Result::fail("The preset changed elsewhere. Cancel and reopen it to edit.");
    TemporaryFile staging(file, file.getSiblingFile(Uuid().toString() + ".tmp"));
    {
        FileInputStream input(file);
        if (!before || !input.openedOk()) return Result::fail("Could not read the preset file.");
        ZipFile prior(input);
        const auto* chain = prior.getEntry("chain.xml");
        if (!chain || chain->uncompressedSize <= 0) return Result::fail("The preset file has no valid chain.xml.");
        auto json = readMetadata(prior);
        if (!(fieldsFor(json, expected.relativePath) == expected.metadata)) return conflict;
        if (metadata == expected.metadata) return Result::ok();

        ZipFile::Builder zip;
        std::vector<const ZipFile::ZipEntry*> copied;
        for (int i = 0; i < prior.getNumEntries(); ++i) {
            const auto& entry = *prior.getEntry(i);
            if (entry.filename == metadataPath) continue;
            std::unique_ptr<InputStream> stream(prior.createStreamForEntry(i));
            if (!stream || entry.isSymbolicLink) return Result::fail("Could not preserve all of the original preset contents.");
            zip.addEntry(new ArchiveEntryStream(std::move(stream), entry.uncompressedSize), 1, entry.filename, entry.fileTime);
            copied.push_back(&entry);
        }
        if (auto result = addMetadata(zip, metadata, std::move(json)); result.failed()) return result;
        if (auto result = writeArchive(zip, staging.getFile()); result.failed()) return result;
        ZipFile written(staging.getFile());
        const auto incomplete = Result::fail("Could not finish writing the preset.");
        if (written.getNumEntries() != (int)copied.size() + 1 || !(fieldsFor(readMetadata(written), expected.relativePath) == metadata))
            return incomplete;
        for (int i = 0; i < (int)copied.size(); ++i) {
            const auto* entry = written.getEntry(i);
            if (entry->filename != copied[i]->filename || entry->uncompressedSize != copied[i]->uncompressedSize) return incomplete;
        }
    }
    // Close the ZIP reader before Windows replaces the destination. A concurrent index read may briefly share it.
    return publishReplacement(staging.getFile(), file, before, conflict,
                              Result::fail("Could not save preset info. Check file permissions and whether the file is in use."));
}

struct DirectoryWatch {
    HANDLE handle = INVALID_HANDLE_VALUE;
    ~DirectoryWatch() { close(); }
    void close() {
        if (handle != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle);
        handle = INVALID_HANDLE_VALUE;
    }
    void watch(const File& folder, bool includeSubfolders = true) {
        close();
        handle = FindFirstChangeNotificationW(folder.getFullPathName().toWideCharPointer(), includeSubfolders,
                                              FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
    }
    bool changed() const {
        return handle != INVALID_HANDLE_VALUE && WaitForSingleObject(handle, 0) != WAIT_TIMEOUT;
    }
};
}

PresetLibrary::PresetLibrary()
    : PresetLibrary(File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("RigLoom/Presets"),
                    rigLoomDataFolder().getChildFile("preset-directory.txt")) {}

PresetLibrary::PresetLibrary(File defaultRoot, File setting)
    : defaultFolder(std::move(defaultRoot)), preference(std::move(setting)) {
    auto initial = std::make_shared<Index>();
    initial->folder = configuredFolder();
    index = std::move(initial);
    worker = std::thread([this] { run(); });
}

PresetLibrary::~PresetLibrary() {
    writers.removeAllJobs(false, -1);
    stopping = true;
    wake.signal();
    CancelSynchronousIo(worker.native_handle());
    worker.join();
}

std::shared_ptr<const PresetLibrary::Index> PresetLibrary::snapshot() const {
    const ScopedLock guard(lock);
    return index;
}

File PresetLibrary::configuredFolder() const {
    const auto saved = preference.loadFileAsString().trim();
    return File::isAbsolutePath(saved) ? File(saved) : defaultFolder;
}

void PresetLibrary::refresh() {
    ++requested;
    wake.signal();
}

String PresetLibrary::displayName(ZipFile& zip, const File& file) {
    const auto name = field(readMetadata(zip), "name");
    return name.isNotEmpty() ? name : file.getFileNameWithoutExtension();
}

StringArray PresetLibrary::parseTags(const String& text) {
    return normalizedTags(StringArray::fromTokens(text, ",\r\n", {}));
}

PresetLibrary::Metadata PresetLibrary::metadataForFile(const File& file, const File& libraryFolder) {
    if (!file.existsAsFile()) return {};
    ZipFile zip(file);
    const auto path = file.isAChildOf(libraryFolder) ? file.getRelativePathFrom(libraryFolder) : file.getFileName();
    return fieldsFor(readMetadata(zip), path);
}

String PresetLibrary::chainRevision(const void* bytes, size_t size) {
    return SHA256(bytes, size).toHexString();
}

Result PresetLibrary::replaceChain(const File& file, const String& xml, const String& expectedRevision) {
    const auto conflict = Result::fail("This preset's effect chain changed elsewhere, or the original version could not be verified. Save a copy to keep your changes.");
    if (file == File() || expectedRevision.isEmpty()) return conflict;
    PresetWriteLock lock;
    if (!lock.acquired()) return Result::fail("The preset is being saved. Try again in a moment.");
    const auto before = fileStamp(file);
    if (!before) return conflict;

    TemporaryFile staging(file, file.getSiblingFile(Uuid().toString() + ".tmp"));
    {
        FileInputStream input(file);
        if (!input.openedOk()) return input.getStatus();
        ZipFile prior(input);
        const auto* chain = prior.getEntry("chain.xml");
        if (!chain || chain->isSymbolicLink || chain->uncompressedSize <= 0 || chain->uncompressedSize > maxChainBytes)
            return conflict;
        std::unique_ptr<InputStream> content(prior.createStreamForEntry(*chain));
        if (!content || !SHA256(*content, chain->uncompressedSize).toHexString().equalsIgnoreCase(expectedRevision)) return conflict;

        ZipFile::Builder zip;
        zip.addEntry(new MemoryInputStream(xml.toRawUTF8(), xml.getNumBytesAsUTF8(), false), 6, "chain.xml", Time::getCurrentTime());
        for (int i = 0; i < prior.getNumEntries(); ++i) {
            const auto& entry = *prior.getEntry(i);
            if (&entry == chain) continue;
            if (entry.filename == "chain.xml") return conflict;
            std::unique_ptr<InputStream> stream(prior.createStreamForEntry(i));
            if (!stream || entry.isSymbolicLink) return Result::fail("Could not preserve all of the original preset contents.");
            zip.addEntry(new ArchiveEntryStream(std::move(stream), entry.uncompressedSize), 1, entry.filename, entry.fileTime);
        }
        if (auto result = writeArchive(zip, staging.getFile()); result.failed()) return result;
    }
    return publishReplacement(staging.getFile(), file, before, conflict,
                              Result::fail("Could not save the preset. Check file permissions and whether the file is in use."));
}

static Result writeSnapshotArchive(const File& staging, const String& xml, const File& original,
                                   const PresetLibrary::Metadata* metadata, bool copying) {
    std::unique_ptr<FileInputStream> originalStream;
    std::unique_ptr<ZipFile> prior;
    ZipFile::Builder zip;
    zip.addEntry(new MemoryInputStream(xml.toRawUTF8(),xml.getNumBytesAsUTF8(),false),6,"chain.xml",Time::getCurrentTime());
    if(original.existsAsFile()){
        originalStream = original.createInputStream();
        if (!originalStream) return Result::fail("Could not open the original preset media.");
        prior = std::make_unique<ZipFile>(*originalStream);
        for(int i=0;i<prior->getNumEntries();++i){
            const auto& e=*prior->getEntry(i);
            const auto& path=e.filename;
            const bool copyInfo = copying && path == metadataPath;
            if (copyInfo) {
                if (auto info = readMetadata(*prior); info.isObject() && info.hasProperty("name")) {
                    info.getDynamicObject()->removeProperty("name");
                    const auto text = JSON::toString(info, true);
                    zip.addEntry(new MemoryInputStream(text.toRawUTF8(), text.getNumBytesAsUTF8(), true), 6, path, e.fileTime);
                    continue;
                }
            }
            if(!copyInfo && path!="preview.json"&&!(path.startsWith("media/preview.")&&!path.substring(6).containsAnyOf("/\\")))continue;
            std::unique_ptr<InputStream> input(prior->createStreamForEntry(e));
            if(!input)return Result::fail("Could not read the original preset media.");
            zip.addEntry(new ArchiveEntryStream(std::move(input), e.uncompressedSize), 0, path, e.fileTime);
        }
    }
    if (metadata)
        if (auto result = addMetadata(zip, *metadata); result.failed()) return result;
    return writeArchive(zip, staging);
}

Result PresetLibrary::writeNew(const File& target, const String& xml, const File& original, const Metadata* metadata) {
    if(target.exists())return Result::fail("A preset with this name already exists.");
    TemporaryFile staging(target,target.getSiblingFile(Uuid().toString()+".tmp"));
    if (auto result = writeSnapshotArchive(staging.getFile(), xml, original, metadata, false); result.failed()) return result;
    // Publish in the same folder without replacing a file created concurrently by another instance.
    if(!MoveFileExW(staging.getFile().getFullPathName().toWideCharPointer(),target.getFullPathName().toWideCharPointer(),0))
        return Result::fail(target.exists()?"A preset with this name already exists.":"Could not create the preset in this folder.");
    return Result::ok();
}

Result PresetLibrary::writeCopy(const File& target, const String& xml, const File& original) {
    PresetWriteLock lock;
    if (!lock.acquired()) return Result::fail("The preset is being saved. Try again in a moment.");
    const auto before = fileStamp(target);
    TemporaryFile staging(target, target.getSiblingFile(Uuid().toString() + ".tmp"));
    if (auto result = writeSnapshotArchive(staging.getFile(), xml, original, nullptr, true); result.failed()) return result;
    if (before) return publishReplacement(staging.getFile(), target, before,
        Result::fail("The destination changed while saving. Choose the file again."),
        Result::fail("Could not save the preset. Check file permissions and whether the file is in use."));
    if (MoveFileExW(staging.getFile().getFullPathName().toWideCharPointer(),target.getFullPathName().toWideCharPointer(),0))
        return Result::ok();
    return Result::fail(target.exists() ? "The destination changed while saving. Choose the file again."
                                       : "Could not create the preset in this folder.");
}

void PresetLibrary::saveMetadata(File file, Entry expected, Metadata metadata, std::function<void(Result)> done) {
    writers.addJob([this, file = std::move(file), expected = std::move(expected), metadata = std::move(metadata), done = std::move(done)] {
        const auto result = replaceMetadata(file, expected, metadata);
        refresh();
        MessageManager::callAsync([done, result] { done(result); });
    });
}

void PresetLibrary::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    DirectoryWatch watch, preferenceWatch;
    const auto preferenceFolder = preference.getParentDirectory();
    using Cached = std::pair<FileStamp, Metadata>;
    std::map<String, Cached> cached;
    File cachedFolder;
    uint64_t finished = 0;
    double nextProbe = 0;
    while (!stopping) {
        const auto now = Time::getMillisecondCounterHiRes();
        const bool probe = now >= nextProbe;
        if (probe) nextProbe = now + 4000;
        if (requested != finished || preferenceWatch.changed() || (probe && preferenceWatch.handle == INVALID_HANDLE_VALUE)) {
            // Settings replaces the preference atomically, so watch its parent for renames.
            preferenceWatch.watch(preferenceFolder, false);
            const auto configured = configuredFolder();
            if (configured != snapshot()->folder) {
                auto loading = std::make_shared<Index>();
                loading->folder = configured;
                {
                    const ScopedLock guard(lock);
                    index = std::move(loading);
                    ++requested;
                }
                sendChangeMessage();
            }
        }
        const auto generation = requested.load();
        const auto previous = snapshot();
        const auto folder = previous->folder;
        if (generation != finished || watch.changed()
                || (probe && (watch.handle == INVALID_HANDLE_VALUE || previous->error.isNotEmpty() || !folder.isDirectory()))) {
            auto next = std::make_shared<Index>();
            next->folder = folder;
            next->ready = true;
            if (folder == defaultFolder && folder.createDirectory().failed())
                next->error = "Could not create the default preset folder. Choose another in Settings > Presets.";
            // Arm the watcher before collecting names so changes during enumeration cause a second pass.
            watch.watch(folder);
            const fs::path root(folder.getFullPathName().toWideCharPointer());
            std::error_code error;
            if (cachedFolder != folder) { cached.clear(); cachedFolder = folder; }
            std::map<String, Cached> found;
            if (next->error.isEmpty()) {
                fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
                for (; it != end && !error && !stopping && generation == requested; it.increment(error)) {
                    const auto& path = it->path();
                    if (!String(path.extension().c_str()).equalsIgnoreCase(".vspst")) continue;
                    std::error_code typeError;
                    if (!it->is_regular_file(typeError)) continue;
                    const String relative(path.lexically_relative(root).c_str());
                    const auto file = folder.getChildFile(relative);
                    const auto stamp = fileStamp(file);
                    const auto existing = cached.find(relative);
                    Metadata metadata;
                    if (stamp && existing != cached.end() && *stamp == existing->second.first) metadata = existing->second.second;
                    else {
                        ZipFile zip(file);
                        metadata = fieldsFor(readMetadata(zip), relative);
                    }
                    if (stamp) found.emplace(relative, Cached{*stamp, metadata});
                    next->entries.push_back({relative, std::move(metadata)});
                }
                // skip_permission_denied also hides a failure to open the root itself.
                if (!error && next->entries.empty()) fs::directory_iterator probeRoot(root, error);
                if (error) next->error = String::fromUTF8("Could not read the preset folder. Check the path and permissions.");
            }
            if (stopping) return;
            if (generation != requested || (preferenceWatch.changed() && configuredFolder() != folder)) continue;
            cached = std::move(found);
            std::sort(next->entries.begin(), next->entries.end(), [](const auto& a, const auto& b) {
                const int byName = a.metadata.name.compareNatural(b.metadata.name);
                return byName != 0 ? byName < 0 : a.relativePath.compareNatural(b.relativePath) < 0;
            });
            bool changed = false;
            {
                const ScopedLock guard(lock);
                if (generation != requested) continue;
                changed = !index->ready || index->entries != next->entries || index->error != next->error;
                if (changed) index = std::move(next);
            }
            finished = generation;
            if (changed) sendChangeMessage();
        }
        wake.wait(350);
    }
}
}
