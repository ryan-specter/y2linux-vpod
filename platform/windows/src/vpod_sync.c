/* Folder-to-iTunesDB sync and virtual disk mounting on Windows. */
#include "vpod_sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* Escape single quotes for PowerShell '...' literals and reject control chars. */
static int escape_ps_single(const char *in, char *out, size_t cap) {
    if (!in || !*in || !out || cap < 2) return -1;
    size_t j = 0;
    for (size_t i = 0; in[i]; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c < 0x20 || c == 0x7f) return -1;
        if (c == '\'') {
            if (j + 2 >= cap) return -1;
            out[j++] = '\'';
            out[j++] = '\'';
        } else {
            if (j + 1 >= cap) return -1;
            out[j++] = (char)c;
        }
    }
    out[j] = '\0';
    return 0;
}

/* Reject quotes/control chars in filenames passed to CreateProcessA. */
static int is_safe_arg(const char *s) {
    if (!s || !*s) return 0;
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == '"' || c == '`' || c == '|' || c == '&' || c == ';') return 0;
    }
    return 1;
}

static int run_hidden_cmd(const char *cmd, char *out_buf, size_t out_cap) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (out_buf && out_cap > 0) {
        out_buf[0] = '\0';
        if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    }
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (wr) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = wr;
        si.hStdError = wr;
    }
    char cmd_mut[2048];
    snprintf(cmd_mut, sizeof cmd_mut, "%s", cmd);
    BOOL ok = CreateProcessA(NULL, cmd_mut, NULL, NULL, wr != NULL,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (wr) CloseHandle(wr);
    if (!ok) {
        if (rd) CloseHandle(rd);
        return -1;
    }
    if (rd && out_buf && out_cap > 1) {
        DWORD total = 0, got = 0;
        while (total + 1 < (DWORD)out_cap &&
               ReadFile(rd, out_buf + total, (DWORD)(out_cap - 1 - total), &got, NULL) && got > 0) {
            total += got;
        }
        out_buf[total] = '\0';
        CloseHandle(rd);
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)rc;
}

int vpod_sync_mount_image(const char *image_path, char *out_drive, size_t out_cap) {
    char esc[768];
    if (escape_ps_single(image_path, esc, sizeof esc) != 0) return -1;
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "powershell -NoProfile -Command \"$i=Mount-DiskImage -ImagePath '%s' -PassThru; "
             "($i | Get-Volume).DriveLetter\"",
             esc);
    char buf[64];
    int rc = run_hidden_cmd(cmd, buf, sizeof buf);
    if (rc != 0) return -1;
    while (*buf && (buf[strlen(buf) - 1] == '\r' || buf[strlen(buf) - 1] == '\n' || buf[strlen(buf) - 1] == ' '))
        buf[strlen(buf) - 1] = '\0';
    if (out_drive && out_cap > 3 && buf[0]) {
        snprintf(out_drive, out_cap, "%c:\\", buf[0]);
    }
    return 0;
}

int vpod_sync_unmount_image(const char *image_path) {
    char esc[768];
    if (escape_ps_single(image_path, esc, sizeof esc) != 0) return -1;
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "powershell -NoProfile -Command \"Dismount-DiskImage -ImagePath '%s'\"",
             esc);
    return run_hidden_cmd(cmd, NULL, 0);
}

int vpod_sync_folder(const char *src_folder, const char *mount_root, const char *tools_dir) {
    if (!src_folder || !*src_folder || !mount_root || !*mount_root) return -1;
    char ctl_dir[MAX_PATH], mus_parent[MAX_PATH], music_dir[MAX_PATH], db_path[MAX_PATH], pattern[MAX_PATH];
    snprintf(ctl_dir, sizeof ctl_dir, "%s\\iPod_Control", mount_root);
    snprintf(mus_parent, sizeof mus_parent, "%s\\iPod_Control\\Music", mount_root);
    snprintf(music_dir, sizeof music_dir, "%s\\iPod_Control\\Music\\F00", mount_root);
    snprintf(db_path, sizeof db_path, "%s\\iPod_Control\\iTunes\\iTunesDB", mount_root);
    CreateDirectoryA(ctl_dir, NULL);
    CreateDirectoryA(mus_parent, NULL);
    CreateDirectoryA(music_dir, NULL);

    snprintf(pattern, sizeof pattern, "%s\\*.*", src_folder);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int synced = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!is_safe_arg(fd.cFileName)) continue;
        const char *ext = strrchr(fd.cFileName, '.');
        if (!ext) continue;
        if (_stricmp(ext, ".mp3") != 0 && _stricmp(ext, ".m4a") != 0 &&
            _stricmp(ext, ".wav") != 0 && _stricmp(ext, ".aac") != 0) {
            continue;
        }
        char src_file[MAX_PATH], dst_file[MAX_PATH];
        snprintf(src_file, sizeof src_file, "%s\\%s", src_folder, fd.cFileName);
        snprintf(dst_file, sizeof dst_file, "%s\\%s", music_dir, fd.cFileName);
        if (!CopyFileA(src_file, dst_file, FALSE)) continue;

        if (tools_dir && *tools_dir && is_safe_arg(tools_dir) && is_safe_arg(db_path) && is_safe_arg(dst_file)) {
            char cmd[1536];
            char dev_path[MAX_PATH];
            snprintf(dev_path, sizeof dev_path, ":iPod_Control:Music:F00:%s", fd.cFileName);
            snprintf(cmd, sizeof cmd,
                     "python \"%s\\itunesdb-add-track.py\" \"%s\" \"%s\" \"%s\" \"Synced\" \"%s\"",
                     tools_dir, db_path, dst_file, fd.cFileName, dev_path);
            run_hidden_cmd(cmd, NULL, 0);
        }
        synced++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return synced;
}

#else

int vpod_sync_mount_image(const char *p, char *d, size_t c) { (void)p; (void)d; (void)c; return -1; }
int vpod_sync_unmount_image(const char *p) { (void)p; return -1; }
int vpod_sync_folder(const char *s, const char *m, const char *t) { (void)s; (void)m; (void)t; return -1; }

#endif /* _WIN32 */
