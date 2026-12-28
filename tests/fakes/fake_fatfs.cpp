// An SD card with no file on it: every open fails, so the synth boots on its
// built-in defaults.
#include "fatfs.h"

extern "C" {
FRESULT f_open(FIL*, const TCHAR*, BYTE) { return FR_NO_FILE; }
FRESULT f_close(FIL*) { return FR_OK; }
FRESULT f_read(FIL*, void*, UINT, UINT* br) { *br = 0; return FR_NOT_READY; }
FRESULT f_write(FIL*, const void*, UINT, UINT* bw) { *bw = 0; return FR_NOT_READY; }
FRESULT f_lseek(FIL*, FSIZE_t) { return FR_NOT_READY; }
FRESULT f_truncate(FIL*) { return FR_NOT_READY; }
FRESULT f_sync(FIL*) { return FR_OK; }
FRESULT f_opendir(DIR*, const TCHAR*) { return FR_NO_PATH; }
FRESULT f_closedir(DIR*) { return FR_OK; }
FRESULT f_readdir(DIR*, FILINFO* fno) { fno->fname[0] = 0; return FR_NOT_READY; }
FRESULT f_mkdir(const TCHAR*) { return FR_NOT_READY; }
FRESULT f_unlink(const TCHAR*) { return FR_NO_FILE; }
FRESULT f_rename(const TCHAR*, const TCHAR*) { return FR_NO_FILE; }
FRESULT f_stat(const TCHAR*, FILINFO*) { return FR_NO_FILE; }
FRESULT f_getfree(const TCHAR*, DWORD* nclst, FATFS**) { *nclst = 0; return FR_NOT_READY; }
FRESULT f_expand(FIL*, FSIZE_t, BYTE) { return FR_NOT_READY; }
}
