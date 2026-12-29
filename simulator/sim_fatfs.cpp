// The FatFs functions used by the firmware, on a folder of the PC. Names are
// 8.3 and the case does not matter, as on the device: a file with a long name is
// seen under a short one (LONGNA~1.WAV).
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "fatfs.h"
#include "sim_hardware.h"

namespace fs = std::filesystem;

static fs::path sdFolder = "sdcard";

void simSetSdFolder(const char* path) {
    sdFolder = path;
}

static bool splitShortName(const std::string& name, std::string& base, std::string& extension) {
    const size_t dot = name.rfind('.');
    base = name.substr(0, dot);
    extension = dot == std::string::npos ? "" : name.substr(dot + 1);
    if (base.empty() || base.size() > 8 || extension.size() > 3) {
        return false;
    }
    for (char c : base + extension) {
        if ((unsigned char)c <= ' ' || strchr("\"*+,./:;<=>?[\\]|", c) != nullptr) {
            return false;
        }
    }
    return true;
}

static std::string upper(std::string s) {
    for (char& c : s) {
        c = (char)toupper((unsigned char)c);
    }
    return s;
}

// Short name -> real path.
static std::map<std::string, fs::path> listFolder(const fs::path& folder) {
    std::map<std::string, fs::path> files;
    std::vector<fs::path> longNames;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, error)) {
        std::string base, extension;
        const std::string name = entry.path().filename().string();
        if (splitShortName(name, base, extension)) {
            files[upper(name)] = entry.path();
        } else if (name[0] != '.') {
            longNames.push_back(entry.path());
        }
    }
    std::sort(longNames.begin(), longNames.end());
    for (const fs::path& path : longNames) {
        std::string base, extension;
        splitShortName(path.filename().string(), base, extension);
        std::string clean[2];
        for (char c : base) {
            if (isalnum((unsigned char)c) || c == '_' || c == '-') {
                clean[0] += c;
            }
        }
        for (char c : extension) {
            if (isalnum((unsigned char)c)) {
                clean[1] += c;
            }
        }
        for (int n = 1;; n++) {
            const std::string tail = "~" + std::to_string(n);
            std::string name = clean[0].substr(0, 8 - tail.size()) + tail;
            if (!clean[1].empty()) {
                name += "." + clean[1].substr(0, 3);
            }
            if (files.emplace(upper(name), path).second) {
                break;
            }
        }
    }
    return files;
}

// "0:/pfm3/mix.dfl" -> path on the PC. FR_NO_FILE: only the last part is missing.
static FRESULT resolve(const TCHAR* name, fs::path& path) {
    std::string rest = name;
    if (rest.compare(0, 2, "0:") == 0) {
        rest = rest.substr(2);
    }
    path = sdFolder;
    size_t start = 0;
    while (start < rest.size()) {
        const size_t slash = std::min(rest.find('/', start), rest.size());
        const std::string part = rest.substr(start, slash - start);
        start = slash + 1;
        if (part.empty()) {
            continue;
        }
        std::string base, extension;
        if (!splitShortName(part, base, extension)) {
            return FR_INVALID_NAME;
        }
        const std::map<std::string, fs::path> files = listFolder(path);
        const auto found = files.find(upper(part));
        if (found == files.end()) {
            path /= part;
            return start < rest.size() ? FR_NO_PATH : FR_NO_FILE;
        }
        path = found->second;
    }
    return FR_OK;
}

static FILE* handle(FIL* fp) {
    return (FILE*)fp->obj.fs;
}

static void fillInfo(const std::string& shortName, const fs::path& path, FILINFO* info) {
    memset(info, 0, sizeof(FILINFO));
    std::error_code error;
    if (fs::is_directory(path, error)) {
        info->fattrib = AM_DIR;
    } else {
        info->fsize = (FSIZE_t)fs::file_size(path, error);
    }
    strncpy(info->fname, shortName.c_str(), sizeof(info->fname) - 1);
}

extern "C" {
FRESULT f_open(FIL* fp, const TCHAR* name, BYTE mode) {
    memset(fp, 0, sizeof(FIL));
    fs::path path;
    const FRESULT found = resolve(name, path);
    if (found != FR_OK && found != FR_NO_FILE) {
        return found;
    }
    const bool create = (mode & (FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS)) != 0;
    if (found == FR_NO_FILE && !create) {
        return FR_NO_FILE;
    }
    if (found == FR_OK && (mode & FA_CREATE_NEW) != 0) {
        return FR_EXIST;
    }
    if (found == FR_OK && fs::is_directory(path)) {
        return FR_NO_FILE;
    }
    const bool truncate = found == FR_NO_FILE || (mode & FA_CREATE_ALWAYS) != 0;
    FILE* file = fopen(path.c_str(), truncate ? "w+b" : ((mode & FA_WRITE) != 0 ? "r+b" : "rb"));
    if (file == nullptr) {
        return FR_DENIED;
    }
    fseek(file, 0, SEEK_END);
    fp->obj.fs = (FATFS*)file;
    fp->obj.objsize = (FSIZE_t)ftell(file);
    fp->flag = mode;
    fseek(file, 0, SEEK_SET);
    if ((mode & FA_OPEN_APPEND) == FA_OPEN_APPEND) {
        return f_lseek(fp, fp->obj.objsize);
    }
    return FR_OK;
}

FRESULT f_close(FIL* fp) {
    if (handle(fp) == nullptr) {
        return FR_INVALID_OBJECT;
    }
    const int result = fclose(handle(fp));
    fp->obj.fs = nullptr;
    return result == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_read(FIL* fp, void* buffer, UINT size, UINT* done) {
    *done = 0;
    if (handle(fp) == nullptr) {
        return FR_INVALID_OBJECT;
    }
    fseek(handle(fp), (long)fp->fptr, SEEK_SET);
    *done = (UINT)fread(buffer, 1, size, handle(fp));
    fp->fptr += *done;
    return FR_OK;
}

FRESULT f_write(FIL* fp, const void* buffer, UINT size, UINT* done) {
    *done = 0;
    if (handle(fp) == nullptr) {
        return FR_INVALID_OBJECT;
    }
    if ((fp->flag & FA_WRITE) == 0) {
        return FR_DENIED;
    }
    fseek(handle(fp), (long)fp->fptr, SEEK_SET);
    *done = (UINT)fwrite(buffer, 1, size, handle(fp));
    fp->fptr += *done;
    if (fp->fptr > fp->obj.objsize) {
        fp->obj.objsize = fp->fptr;
    }
    return *done == size ? FR_OK : FR_DISK_ERR;
}

FRESULT f_lseek(FIL* fp, FSIZE_t offset) {
    if (handle(fp) == nullptr) {
        return FR_INVALID_OBJECT;
    }
    if (offset > fp->obj.objsize) {
        if ((fp->flag & FA_WRITE) == 0) {
            offset = fp->obj.objsize;
        } else {
            // Moving past the end makes the file longer.
            fflush(handle(fp));
            if (ftruncate(fileno(handle(fp)), (off_t)offset) != 0) {
                return FR_DISK_ERR;
            }
            fp->obj.objsize = offset;
        }
    }
    fp->fptr = offset;
    return FR_OK;
}

FRESULT f_truncate(FIL* fp) {
    if (handle(fp) == nullptr) {
        return FR_INVALID_OBJECT;
    }
    fflush(handle(fp));
    if (ftruncate(fileno(handle(fp)), (off_t)fp->fptr) != 0) {
        return FR_DISK_ERR;
    }
    fp->obj.objsize = fp->fptr;
    return FR_OK;
}

FRESULT f_sync(FIL* fp) {
    return handle(fp) != nullptr && fflush(handle(fp)) == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_stat(const TCHAR* name, FILINFO* info) {
    fs::path path;
    const FRESULT result = resolve(name, path);
    if (result == FR_OK && info != nullptr) {
        const std::string text = name;
        fillInfo(upper(text.substr(text.rfind('/') + 1)), path, info);
    }
    return result;
}

FRESULT f_unlink(const TCHAR* name) {
    fs::path path;
    const FRESULT result = resolve(name, path);
    std::error_code error;
    return result != FR_OK ? result : (fs::remove(path, error) ? FR_OK : FR_DENIED);
}

FRESULT f_rename(const TCHAR* from, const TCHAR* to) {
    fs::path source, target;
    FRESULT result = resolve(from, source);
    if (result != FR_OK) {
        return result;
    }
    result = resolve(to, target);
    if (result != FR_NO_FILE) {
        return result == FR_OK ? FR_EXIST : result;
    }
    std::error_code error;
    fs::rename(source, target, error);
    return error ? FR_DENIED : FR_OK;
}

FRESULT f_mkdir(const TCHAR* name) {
    fs::path path;
    const FRESULT result = resolve(name, path);
    if (result != FR_NO_FILE) {
        return result == FR_OK ? FR_EXIST : result;
    }
    std::error_code error;
    return fs::create_directory(path, error) ? FR_OK : FR_DENIED;
}

// The list is made at once and lives until the end or f_closedir().
struct FolderList {
    std::map<std::string, fs::path> files;
    std::map<std::string, fs::path>::iterator next;
};

FRESULT f_opendir(DIR* dir, const TCHAR* name) {
    memset(dir, 0, sizeof(DIR));
    fs::path path;
    const FRESULT result = resolve(name, path);
    if (result != FR_OK || !fs::is_directory(path)) {
        return result == FR_INVALID_NAME ? result : FR_NO_PATH;
    }
    FolderList* list = new FolderList;
    list->files = listFolder(path);
    list->next = list->files.begin();
    dir->obj.fs = (FATFS*)list;
    return FR_OK;
}

FRESULT f_readdir(DIR* dir, FILINFO* info) {
    FolderList* list = (FolderList*)dir->obj.fs;
    if (list == nullptr) {
        return FR_INVALID_OBJECT;
    }
    if (info == nullptr) {
        list->next = list->files.begin();
    } else if (list->next == list->files.end()) {
        memset(info, 0, sizeof(FILINFO));
    } else {
        fillInfo(list->next->first, list->next->second, info);
        ++list->next;
    }
    return FR_OK;
}

FRESULT f_closedir(DIR* dir) {
    delete (FolderList*)dir->obj.fs;
    dir->obj.fs = nullptr;
    return FR_OK;
}
}
