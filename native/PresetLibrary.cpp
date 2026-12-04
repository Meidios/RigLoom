#include "PresetLibrary.h"
#include "RigLoomPaths.h"
#include <filesystem>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace vstools {
using namespace juce;
namespace fs = std::filesystem;

namespace {
struct DirectoryWatch {
    HANDLE handle = INVALID_HANDLE_VALUE;
    ~DirectoryWatch() { close(); }
    void close() {
        if (handle != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle);
        handle = INVALID_HANDLE_VALUE;
    }
    void watch(const File& folder) {
        close();
        handle = FindFirstChangeNotificationW(folder.getFullPathName().toWideCharPointer(), TRUE,
                                              FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME);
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
    const auto saved = preference.loadFileAsString().trim();
    auto initial = std::make_shared<Index>();
    initial->folder = File::isAbsolutePath(saved) ? File(saved) : defaultFolder;
    index = std::move(initial);
    worker = std::thread([this] { run(); });
}

PresetLibrary::~PresetLibrary() {
    stopping = true;
    wake.signal();
    CancelSynchronousIo(worker.native_handle());
    worker.join();
}

std::shared_ptr<const PresetLibrary::Index> PresetLibrary::snapshot() const {
    const ScopedLock guard(lock);
    return index;
}

Result PresetLibrary::selectFolder(const File& folder) {
    if (folder == File()) return Result::fail(String::fromUTF8("Choose a preset folder."));
    if (snapshot()->folder != folder) {
        const auto setting = folder == defaultFolder ? String("default") : folder.getFullPathName();
        if (preference.getParentDirectory().createDirectory().failed() || !preference.replaceWithText(setting))
            return Result::fail(String::fromUTF8("Could not save the preset folder."));
        auto next = std::make_shared<Index>();
        next->folder = folder;
        {
            const ScopedLock guard(lock);
            index = std::move(next);
            ++requested;
        }
        sendChangeMessage();
        wake.signal();
    } else refresh();
    return Result::ok();
}

void PresetLibrary::refresh() {
    ++requested;
    wake.signal();
}

Result PresetLibrary::writeNew(const File& target,const String& xml,const File& original){
    if(target.exists())return Result::fail("A preset with this name already exists.");
    TemporaryFile staging(target,target.getSiblingFile(Uuid().toString()+".tmp"));
    std::unique_ptr<ZipFile> prior;
    ZipFile::Builder zip;
    zip.addEntry(new MemoryInputStream(xml.toRawUTF8(),xml.getNumBytesAsUTF8(),false),6,"chain.xml",Time::getCurrentTime());
    if(original.existsAsFile()){
        prior=std::make_unique<ZipFile>(original);
        for(int i=0;i<prior->getNumEntries();++i){
            const auto& e=*prior->getEntry(i);
            const auto& path=e.filename;
            if(path!="preview.json"&&!(path.startsWith("media/preview.")&&!path.substring(5).containsAnyOf("/\\")))continue;
            auto* input=prior->createStreamForEntry(e);
            if(!input)return Result::fail("Could not read the original preset media.");
            zip.addEntry(input,0,path,e.fileTime);
        }
    }
    {
        auto stream=staging.getFile().createOutputStream();
        if(!stream||!zip.writeToStream(*stream,nullptr))return Result::fail("Could not write the preset file.");
        stream->flush();if(stream->getStatus().failed())return stream->getStatus();
    }
    // Publish in the same folder without replacing a file created concurrently by another instance.
    if(!MoveFileExW(staging.getFile().getFullPathName().toWideCharPointer(),target.getFullPathName().toWideCharPointer(),0))
        return Result::fail(target.exists()?"A preset with this name already exists.":"Could not create the preset in this folder.");
    return Result::ok();
}

void PresetLibrary::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    DirectoryWatch watch;
    uint64_t finished = 0;
    double nextProbe = 0;
    while (!stopping) {
        const auto generation = requested.load();
        const auto previous = snapshot();
        const auto folder = previous->folder;
        const auto now = Time::getMillisecondCounterHiRes();
        const bool probe = now >= nextProbe;
        if (probe) nextProbe = now + 4000;
        if (generation != finished || watch.changed()
                || (probe && (watch.handle == INVALID_HANDLE_VALUE || previous->error.isNotEmpty() || !folder.isDirectory()))) {
            auto next = std::make_shared<Index>();
            next->folder = folder;
            next->ready = true;
            if (folder == defaultFolder && folder.createDirectory().failed())
                next->error = String::fromUTF8("Could not create the default preset folder. Choose another folder.");
            // Arm the watcher before collecting names so changes during enumeration cause a second pass.
            watch.watch(folder);
            const fs::path root(folder.getFullPathName().toWideCharPointer());
            std::error_code error;
            if (next->error.isEmpty()) {
                fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
                for (; it != end && !error && !stopping && generation == requested; it.increment(error)) {
                    const auto& path = it->path();
                    if (!String(path.extension().c_str()).equalsIgnoreCase(".vspst")) continue;
                    std::error_code typeError;
                    if (it->is_regular_file(typeError)) next->files.add(String(path.lexically_relative(root).c_str()));
                }
                // skip_permission_denied also hides a failure to open the root itself.
                if (!error && next->files.isEmpty()) fs::directory_iterator probeRoot(root, error);
                if (error) next->error = String::fromUTF8("Could not read the preset folder. Check the path and permissions.");
            }
            if (stopping) return;
            if (generation != requested) continue;
            next->files.sortNatural();
            bool changed = false;
            {
                const ScopedLock guard(lock);
                if (generation != requested) continue;
                changed = !index->ready || index->files != next->files || index->error != next->error;
                if (changed) index = std::move(next);
            }
            finished = generation;
            if (changed) sendChangeMessage();
        }
        wake.wait(350);
    }
}
}
