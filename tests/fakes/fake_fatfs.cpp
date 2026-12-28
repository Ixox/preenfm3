// An SD card with no file on it: every open fails, so the synth boots on its
// built-in defaults. A test can put one WAV file in 0:/samples, or let the firmware
// write one there, which replaces it.
#include "fatfs.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

static std::string cardFile; // name in 0:/samples, empty = none
static std::vector<uint8_t> cardData;
static bool cardListed = false;
static bool cardWritable = false;

void fakeCardSetSample(const std::string& name, const std::vector<uint8_t>& data) {
    cardFile = name;
    cardData = data;
}

void fakeCardSetWritable(bool writable) { cardWritable = writable; }
// Name and content of the file, empty = none.
const std::string& fakeCardFile() { return cardFile; }
const std::vector<uint8_t>& fakeCardData() { return cardData; }

extern "C" {
FRESULT f_open(FIL* file, const TCHAR* path, BYTE mode) {
    if (cardWritable && (mode & FA_WRITE) && strncmp(path, "0:/samples/", 11) == 0) {
        cardFile = path + 11;
        cardData.clear();
        memset(file, 0, sizeof(*file));
        return FR_OK;
    }
    if (cardFile.empty() || (mode & FA_WRITE) || "0:/samples/" + cardFile != path) {
        return FR_NO_FILE;
    }
    memset(file, 0, sizeof(*file));
    file->obj.objsize = (FSIZE_t)cardData.size();
    return FR_OK;
}
FRESULT f_close(FIL*) { return FR_OK; }
FRESULT f_read(FIL* file, void* out, UINT size, UINT* br) {
    *br = 0;
    if (cardFile.empty()) {
        return FR_NOT_READY;
    }
    const size_t left = file->fptr < cardData.size() ? cardData.size() - file->fptr : 0;
    *br = (UINT)(size < left ? size : left);
    memcpy(out, cardData.data() + file->fptr, *br);
    file->fptr += *br;
    return FR_OK;
}
FRESULT f_write(FIL* file, const void* data, UINT size, UINT* bw) {
    *bw = 0;
    if (!cardWritable) {
        return FR_NOT_READY;
    }
    if (cardData.size() < file->fptr + size) {
        cardData.resize(file->fptr + size);
    }
    memcpy(cardData.data() + file->fptr, data, size);
    file->fptr += size;
    *bw = size;
    return FR_OK;
}
FRESULT f_lseek(FIL* file, FSIZE_t position) {
    if (cardFile.empty()) {
        return FR_NOT_READY;
    }
    file->fptr = position < cardData.size() ? position : (FSIZE_t)cardData.size();
    return FR_OK;
}
FRESULT f_truncate(FIL*) { return FR_NOT_READY; }
FRESULT f_sync(FIL*) { return FR_OK; }
FRESULT f_opendir(DIR*, const TCHAR* path) {
    cardListed = false;
    return cardFile.empty() || strcmp(path, "0:/samples") != 0 ? FR_NO_PATH : FR_OK;
}
FRESULT f_closedir(DIR*) { return FR_OK; }
FRESULT f_readdir(DIR*, FILINFO* fno) {
    fno->fname[0] = 0;
    if (cardFile.empty()) {
        return FR_NOT_READY;
    }
    if (!cardListed) {
        cardListed = true;
        fno->fattrib = 0;
        strncpy(fno->fname, cardFile.c_str(), 12);
        fno->fname[12] = 0;
    }
    return FR_OK;
}
FRESULT f_mkdir(const TCHAR*) { return FR_NOT_READY; }
FRESULT f_unlink(const TCHAR* path) {
    if (!cardWritable || cardFile.empty() || "0:/samples/" + cardFile != path) {
        return FR_NO_FILE;
    }
    cardFile.clear();
    cardData.clear();
    return FR_OK;
}
FRESULT f_rename(const TCHAR*, const TCHAR*) { return FR_NO_FILE; }
FRESULT f_stat(const TCHAR*, FILINFO*) { return FR_NO_FILE; }
FRESULT f_getfree(const TCHAR*, DWORD* nclst, FATFS**) { *nclst = 0; return FR_NOT_READY; }
FRESULT f_expand(FIL*, FSIZE_t, BYTE) { return FR_NOT_READY; }
}
