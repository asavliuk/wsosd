/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Черга: прапорці, контекстне меню і дії з файлами
 * (відкрити, показати в папці, перейменувати, властивості, видалити в Кошик). */
#include "app.h"

static void show_metadata(int row);
#include "platform.h"   /* шляхи й файли */

#include <shellapi.h>
#include <shlobj.h>   /* DROPFILES */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_menu_row = -1;   /* рядок, для якого відкрито меню */

/* ------------------------------------------------------------------ */
/* допоміжне                                                           */
/* ------------------------------------------------------------------ */

static int get_item(int row, wsosd_batch_item *it)
{
    return row >= 0 && wsosd_batch_get(g_app.batch, row, it);
}

static int busy(void)
{
    if (!wsosd_batch_running(g_app.batch)) return 0;
    set_status(T(S_BUSY_FILE));
    MessageBeep(MB_ICONWARNING);
    return 1;
}

static const char *main_file(const wsosd_batch_item *it)
{
    return it->video[0] ? it->video : (it->osd[0] ? it->osd : it->srt);
}

static void reselect(int row)
{
    int n = wsosd_batch_count(g_app.batch);
    if (row >= n) row = n - 1;
    if (row >= 0) ListView_SetItemState(g_app.list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    preview_select(row);
}

static void shell_open(const char *path, const wchar_t *verb)
{
    wchar_t *w = u8_to_w(path);
    if (!w) return;
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_INVOKEIDLIST;   /* потрібно для дієслова "properties" */
    sei.hwnd = g_app.hwnd;
    sei.lpVerb = verb;
    sei.lpFile = w;
    sei.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&sei);
    free(w);
}

/* ------------------------------------------------------------------ */
/* надіслати в Signal / WhatsApp                                        */
/* ------------------------------------------------------------------ */

/* Файл у буфер обміну як «скопійований у Провіднику» — його можна вставити (Ctrl+V)
 * у чат WhatsApp, Signal, Telegram, пошту тощо. */
static int copy_file_to_clipboard(const char *path)
{
    wchar_t *w = u8_to_w(path);
    if (!w) return 0;
    size_t wl = wcslen(w);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + (wl + 2) * sizeof(wchar_t));
    HGLOBAL he = GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD));
    int ok = 0;
    if (hg && he) {
        DROPFILES *df = (DROPFILES *)GlobalLock(hg);
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        memcpy((char *)df + sizeof(DROPFILES), w, wl * sizeof(wchar_t));   /* + два нулі (ZEROINIT) */
        GlobalUnlock(hg);
        DWORD *eff = (DWORD *)GlobalLock(he);
        *eff = 1;   /* DROPEFFECT_COPY */
        GlobalUnlock(he);
        if (OpenClipboard(g_app.hwnd)) {
            EmptyClipboard();
            ok = SetClipboardData(CF_HDROP, hg) != NULL;
            if (ok) hg = NULL;
            UINT fmt = RegisterClipboardFormatW(L"Preferred DropEffect");
            if (SetClipboardData(fmt, he)) he = NULL;
            CloseClipboard();
        }
    }
    if (hg) GlobalFree(hg);
    if (he) GlobalFree(he);
    free(w);
    return ok;
}

static int protocol_registered(const wchar_t *scheme)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CLASSES_ROOT, scheme, 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    RegCloseKey(k);
    return 1;
}

/* відкриває застосунок; 0 — не встановлено */
static int open_messenger(int signal)
{
    if (signal) {
        /* Signal Desktop ставиться в %LOCALAPPDATA%\Programs\signal-desktop */
        wchar_t exe[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", exe, MAX_PATH);
        if (n && n < MAX_PATH - 48) {
            wcscat(exe, L"\\Programs\\signal-desktop\\Signal.exe");
            if (GetFileAttributesW(exe) != INVALID_FILE_ATTRIBUTES)
                return (INT_PTR)ShellExecuteW(g_app.hwnd, L"open", exe, NULL, NULL, SW_SHOWNORMAL) > 32;
        }
        if (protocol_registered(L"sgnl"))
            return (INT_PTR)ShellExecuteW(g_app.hwnd, L"open", L"sgnl://", NULL, NULL, SW_SHOWNORMAL) > 32;
        return 0;
    }
    if (protocol_registered(L"whatsapp"))   /* WhatsApp з Microsoft Store реєструє whatsapp: */
        return (INT_PTR)ShellExecuteW(g_app.hwnd, L"open", L"whatsapp:", NULL, NULL, SW_SHOWNORMAL) > 32;
    return 0;
}

/* який файл надсилати: готовий результат, інакше саме відео */
static const char *file_to_send(const wsosd_batch_item *it)
{
    if (it->state == WSOSD_JOB_DONE && wsosd_file_size(it->out) > 0) return it->out;
    return main_file(it);
}

static void send_to(int row, int which)   /* 0 — WhatsApp, 1 — Signal, 2 — лише копіювати */
{
    wsosd_batch_item it;
    if (!get_item(row, &it)) return;
    const char *path = file_to_send(&it);
    const char *app = which == 1 ? "Signal" : "WhatsApp";
    char b[600];
    if (!copy_file_to_clipboard(path)) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (which == 2) {
        const char *label = T(S_M_COPY_FILE);   /* «Копіювати файл\tCtrl+C» — без підказки клавіші */
        snprintf(b, sizeof(b), "%.*s: %s", (int)strcspn(label, "\t"), label, wsosd_path_basename(path));
        set_status(b);
        return;
    }
    int opened = open_messenger(which);
    snprintf(b, sizeof(b), T(opened ? S_SEND_COPIED : S_SEND_NO_APP), app);
    double mb = wsosd_file_size(path) / 1e6;
    if (mb > 100) {   /* обидва застосунки обмежують розмір відео */
        size_t l = strlen(b);
        snprintf(b + l, sizeof(b) - l, ". ");
        l = strlen(b);
        snprintf(b + l, sizeof(b) - l, T(S_SEND_BIG), mb, app);
    }
    set_status(b);
}

/* ------------------------------------------------------------------ */
/* прапорці                                                            */
/* ------------------------------------------------------------------ */

void queue_on_item_changed(const NMLISTVIEW *lv)
{
    if (!(lv->uChanged & LVIF_STATE) || lv->iItem < 0) return;
    if (g_app.updating_ui) return;
    /* LVIS_STATEIMAGEMASK: 1 = не позначено, 2 = позначено */
    UINT olds = (lv->uOldState & LVIS_STATEIMAGEMASK) >> 12, news = (lv->uNewState & LVIS_STATEIMAGEMASK) >> 12;
    if (news && olds != news) {
        wsosd_batch_set_checked(g_app.batch, lv->iItem, news == 2);
        queue_refresh(0);
    }
}

static void check_all(int on)
{
    int n = wsosd_batch_count(g_app.batch);
    for (int i = 0; i < n; i++) wsosd_batch_set_checked(g_app.batch, i, on);
    queue_refresh(0);
}

void queue_check_all(int on) { check_all(on); }

/* «Метадані…»: відео, телеметрія і (якщо є) результат */
static void show_metadata(int row)
{
    wsosd_batch_item it;
    if (row < 0 || !wsosd_batch_get(g_app.batch, row, &it)) return;
    size_t cap = 16384, len = 0;
    char *t = (char *)malloc(cap);
    if (!t) return;
    t[0] = 0;
    if (it.video[0]) {
        wsosd_media_info(it.video, t, cap);
        len = strlen(t);
    }
    if (it.osd[0]) {
        wsosd_osd_file of;
        char err[256];
        if (wsosd_osd_load(it.osd, &of, err, sizeof(err)) == 0) {
            len += snprintf(t + len, cap - len, "\nOSD: %s · контролер %s · кадрів %u\n", wsosd_path_basename(it.osd),
                            wsosd_fc_name(of.fc), of.frame_count);
            wsosd_osd_free(&of);
        }
    } else if (len < cap) len += snprintf(t + len, cap - len, "\nOSD: немає файлу .osd\n");
    if (it.srt[0]) {
        wsosd_srt_file sf;
        char err[256];
        if (wsosd_srt_load(it.srt, &sf, err, sizeof(err)) == 0) {
            if (len < cap) len += snprintf(t + len, cap - len, "SRT: %s · записів %u\n", wsosd_path_basename(it.srt),
                                           (unsigned)sf.count);
            wsosd_srt_free(&sf);
        }
    } else if (len < cap) len += snprintf(t + len, cap - len, "SRT: немає файлу .srt\n");
    const char *res = it.out_full[0] ? it.out_full : it.out;
    if (res[0] && wsosd_file_size(res) > 0 && len < cap - 64) {
        len += snprintf(t + len, cap - len, "\n——— %s ———\n", T(S_COL_RESULT));
        wsosd_media_info(res, t + len, cap - len);
    }
    wchar_t *w = u8_to_w(t), *tt = u8_to_w(T(S_META_TITLE));
    MessageBoxW(g_app.hwnd, w, tt, MB_OK | MB_ICONINFORMATION);   /* Ctrl+C копіює весь текст */
    free(w);
    free(tt);
    free(t);
}

/* ------------------------------------------------------------------ */
/* контекстне меню                                                     */
/* ------------------------------------------------------------------ */

static void add_item(HMENU m, int id, wsosd_str text, int enabled)
{
    wchar_t *w = u8_to_w(T(text));
    AppendMenuW(m, MF_STRING | (enabled ? 0 : MF_GRAYED), (UINT_PTR)id, w);
    free(w);
}

void queue_context_menu(int row, int x, int y)
{
    wsosd_batch_item it;
    int have = get_item(row, &it);
    if (x == -1 && y == -1) {   /* з клавіатури: біля вибраного рядка */
        RECT r = {0, 0, 0, 0};
        if (have) ListView_GetItemRect(g_app.list, row, &r, LVIR_LABEL);
        POINT p = {r.left + 8, r.bottom};
        ClientToScreen(g_app.list, &p);
        x = p.x;
        y = p.y;
    }
    int run = wsosd_batch_running(g_app.batch);
    g_menu_row = row;
    HMENU m = CreatePopupMenu();
    add_item(m, ID_M_OPEN, S_M_OPEN, have && it.video[0]);
    add_item(m, ID_M_SHOW, S_M_SHOW, have);
    if (have && it.state == WSOSD_JOB_DONE) add_item(m, ID_M_RERENDER, S_M_RERENDER, !run);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, ID_M_WHATSAPP, S_M_WHATSAPP, have);
    add_item(m, ID_M_SIGNAL, S_M_SIGNAL, have);
    add_item(m, ID_M_COPY_FILE, S_M_COPY_FILE, have);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, ID_M_RENAME, S_M_RENAME, have && !run);
    add_item(m, ID_M_META, S_M_META, have);
    add_item(m, ID_M_PROPS, S_M_PROPS, have);
    add_item(m, ID_M_DELETE, S_M_DELETE, have && !run);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, ID_M_REMOVE, S_M_REMOVE, have && !run);
    add_item(m, ID_M_CHECK_ALL, S_M_CHECK_ALL, wsosd_batch_count(g_app.batch) > 0);
    add_item(m, ID_M_UNCHECK_ALL, S_M_UNCHECK_ALL, wsosd_batch_count(g_app.batch) > 0);
    if (have && it.video[0]) SetMenuDefaultItem(m, ID_M_OPEN, FALSE);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_LEFTALIGN, x, y, 0, g_app.hwnd, NULL);
    DestroyMenu(m);
}

/* ------------------------------------------------------------------ */
/* видалення в Кошик                                                   */
/* ------------------------------------------------------------------ */

static void delete_row(int row)
{
    wsosd_batch_item it;
    if (!get_item(row, &it) || busy()) return;
    const char *files[3] = {it.video, it.osd, it.srt};
    char msg[4096];
    int len = snprintf(msg, sizeof(msg), "%s\n", T(S_DEL_CONFIRM));
    size_t wlen = 1;
    for (int i = 0; i < 3; i++) {
        if (!files[i][0] || !wsosd_file_exists(files[i])) continue;
        len += snprintf(msg + len, sizeof(msg) - (size_t)len, "\n%s", files[i]);
        wchar_t *w = u8_to_w(files[i]);
        if (w) wlen += wcslen(w) + 1;
        free(w);
    }
    if (wlen == 1) {   /* файлів уже немає — просто прибираємо з черги */
        wsosd_batch_remove(g_app.batch, row);
        queue_refresh(1);
        reselect(row);
        return;
    }
    wchar_t *wm = u8_to_w(msg);
    int ok = MessageBoxW(g_app.hwnd, wm, L"wsosd", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK;
    free(wm);
    if (!ok) return;

    /* список для SHFileOperation: рядки через \0, наприкінці подвійний \0 */
    wchar_t *list = (wchar_t *)calloc(wlen + 1, sizeof(wchar_t));
    if (!list) return;
    size_t pos = 0;
    for (int i = 0; i < 3; i++) {
        if (!files[i][0] || !wsosd_file_exists(files[i])) continue;
        wchar_t *w = u8_to_w(files[i]);
        if (!w) continue;
        wcscpy(list + pos, w);
        pos += wcslen(w) + 1;
        free(w);
    }
    preview_release();   /* перегляд тримає відео відкритим */
    SHFILEOPSTRUCTW op;
    memset(&op, 0, sizeof(op));
    op.hwnd = g_app.hwnd;
    op.wFunc = FO_DELETE;
    op.pFrom = list;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
    int rc = SHFileOperationW(&op);
    free(list);
    if (rc == 0 && !op.fAnyOperationsAborted) {
        wsosd_batch_remove(g_app.batch, row);
        queue_refresh(1);
        char b[1200];
        snprintf(b, sizeof(b), "%s: %s", T(S_DELETED), wsosd_path_basename(main_file(&it)));
        set_status(b);
    }
    reselect(row);
}

/* ------------------------------------------------------------------ */
/* перейменування (прямо в таблиці, F2)                                */
/* ------------------------------------------------------------------ */

static int rename_one(const char *from, const char *to)
{
    wchar_t *a = u8_to_w(from), *b = u8_to_w(to);
    int ok = a && b && MoveFileExW(a, b, 0);   /* без заміни наявного файлу */
    free(a);
    free(b);
    return ok;
}

/* "D:\DVR\AvatarG0001.osd" + "Політ над озером" -> "D:\DVR\Політ над озером.osd" */
static void sibling(const char *path, const char *stem, char *out, size_t n)
{
    char dir[1024];
    wsosd_path_dirname(path, dir, sizeof(dir));
    char name[1200];
    snprintf(name, sizeof(name), "%s%s", stem, wsosd_path_ext(path));
    wsosd_path_join(out, n, dir, name);
}

static int do_rename(int row, const char *new_name)
{
    wsosd_batch_item it;
    if (!get_item(row, &it) || busy()) return 0;
    /* нове ім'я без розширення — розширення лишаємо старе */
    char stem[1024];
    const char *ext = wsosd_path_ext(new_name);
    const char *old_ext = wsosd_path_ext(main_file(&it));
    if (ext[0] && !wsosd_strcasecmp(ext, old_ext)) wsosd_path_strip_ext(new_name, stem, sizeof(stem));
    else snprintf(stem, sizeof(stem), "%s", new_name);
    /* прибрати пробіли по краях і заборонені символи */
    size_t n = strlen(stem);
    while (n && (stem[n - 1] == ' ' || stem[n - 1] == '.')) stem[--n] = 0;
    if (!stem[0] || strpbrk(stem, "\\/:*?\"<>|")) return 0;

    const char *src[3] = {it.video, it.osd, it.srt};
    char dst[3][1024];
    for (int i = 0; i < 3; i++) {
        dst[i][0] = 0;
        if (!src[i][0]) continue;
        sibling(src[i], stem, dst[i], sizeof(dst[i]));
        if (!wsosd_strcasecmp(src[i], dst[i])) return 1;   /* те саме ім'я */
        if (wsosd_file_exists(dst[i])) return 0;           /* не перезаписуємо чужі файли */
    }
    preview_release();
    int done = 0, ok = 1;
    for (int i = 0; i < 3 && ok; i++) {
        if (!src[i][0]) continue;
        if (rename_one(src[i], dst[i])) done |= 1 << i;
        else ok = 0;
    }
    if (!ok) {   /* відкочуємо вже перейменовані */
        for (int i = 0; i < 3; i++)
            if (done & (1 << i)) rename_one(dst[i], src[i]);
        reselect(row);
        return 0;
    }
    wsosd_batch_set_paths(g_app.batch, row, it.video[0] ? dst[0] : NULL, it.osd[0] ? dst[1] : NULL,
                          it.srt[0] ? dst[2] : NULL);
    char b[1200];
    snprintf(b, sizeof(b), "%s: %s", T(S_RENAMED), stem);
    set_status(b);
    reselect(row);
    return 1;
}

int queue_rename(int row, const char *new_name)
{
    return do_rename(row, new_name);
}

LRESULT queue_on_label_edit(NMHDR *nh)
{
    NMLVDISPINFOW *di = (NMLVDISPINFOW *)nh;
    if (nh->code == LVN_BEGINLABELEDITW) {
        if (wsosd_batch_running(g_app.batch)) {
            busy();
            return TRUE;   /* заборонити */
        }
        g_app.editing = 1;
        return FALSE;
    }
    /* LVN_ENDLABELEDITW */
    g_app.editing = 0;
    if (!di->item.pszText) return FALSE;   /* Esc */
    char *u = w_to_u8(di->item.pszText);
    int ok = u && do_rename(di->item.iItem, u);
    if (!ok && u) {
        char b[1200];
        snprintf(b, sizeof(b), "%s: %s", T(S_RENAME_FAIL), u);
        set_status(b);
        MessageBeep(MB_ICONWARNING);
    }
    free(u);
    queue_refresh(0);
    return FALSE;   /* текст рядка оновить queue_refresh */
}

/* ------------------------------------------------------------------ */
/* команди меню й клавіші                                              */
/* ------------------------------------------------------------------ */

void queue_menu_command(int id)
{
    int row = g_menu_row >= 0 ? g_menu_row : g_app.sel;
    g_menu_row = -1;
    wsosd_batch_item it;
    int have = get_item(row, &it);
    switch (id) {
    case ID_M_OPEN:
        if (have && it.video[0]) shell_open(it.video, L"open");
        break;
    case ID_M_SHOW:
        if (have) show_in_explorer(main_file(&it));
        break;
    case ID_M_RENAME:
        if (have && !busy()) {
            SetFocus(g_app.list);
            ListView_EditLabel(g_app.list, row);
        }
        break;
    case ID_M_META:
        show_metadata(row);
        break;
    case ID_M_PROPS:
        if (have) shell_open(main_file(&it), L"properties");
        break;
    case ID_M_DELETE:
        delete_row(row);
        break;
    case ID_M_REMOVE:
        if (have && !busy()) {
            wsosd_batch_remove(g_app.batch, row);
            queue_refresh(1);
            reselect(row);
        }
        break;
    case ID_M_CHECK_ALL:
        check_all(1);
        break;
    case ID_M_MASK_ALL: {   /* приховані комірки вибраного файлу — на всі файли черги */
        int n = wsosd_batch_count(g_app.batch);
        for (int i = 0; i < n; i++) wsosd_batch_set_mask(g_app.batch, i, g_app.s.mask, g_app.s.mask_blur);
        InvalidateRect(g_app.list, NULL, FALSE);
        break;
    }
    case ID_M_WHATSAPP:
    case ID_M_SIGNAL:
    case ID_M_COPY_FILE:
        if (have) send_to(row, id == ID_M_WHATSAPP ? 0 : (id == ID_M_SIGNAL ? 1 : 2));
        break;
    case ID_M_RERENDER:
        if (have && !busy()) {
            /* повторно з поточними налаштуваннями: повертаємо в чергу й позначаємо */
            wsosd_batch_reset(g_app.batch, row);
            wsosd_batch_set_checked(g_app.batch, row, 1);
            queue_refresh(0);
        }
        break;
    case ID_M_UNCHECK_ALL:
        check_all(0);
        break;
    }
}

void queue_on_key(WORD vk)
{
    if (vk == VK_F2) {
        g_menu_row = g_app.sel;
        queue_menu_command(ID_M_RENAME);
    } else if (vk == VK_DELETE) {   /* лише прибрати з черги; у Кошик — через меню */
        SendMessageW(g_app.hwnd, WM_COMMAND, MAKEWPARAM(ID_REMOVE, BN_CLICKED), 0);
    } else if (vk == VK_RETURN) {
        g_menu_row = g_app.sel;
        queue_menu_command(ID_M_OPEN);
    } else if (vk == 'C' && GetKeyState(VK_CONTROL) < 0) {
        g_menu_row = g_app.sel;
        queue_menu_command(ID_M_COPY_FILE);
    } else if (vk == 'A' && GetKeyState(VK_CONTROL) < 0) {   /* усі позначені — зняти, інакше позначити */
        int n = wsosd_batch_count(g_app.batch), all = n > 0;
        wsosd_batch_item it;
        for (int i = 0; i < n && all; i++) all = wsosd_batch_get(g_app.batch, i, &it) && it.checked;
        check_all(!all);
    }
}

/* ------------------------------------------------------------------ */
/* перед стартом: що вже відрендерено                                  */
/* ------------------------------------------------------------------ */

typedef HRESULT(WINAPI *task_dialog_fn)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);

#define BTN_RERENDER 1001
#define BTN_SKIP 1002

/* 1 — запускати, 0 — скасовано. Для вже готових відео показує їхні параметри й розмір
 * і питає: перерендерити (з поточними налаштуваннями) чи пропустити. */
int queue_confirm_rerender(void)
{
    int n = wsosd_batch_count(g_app.batch);
    int *rows = (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
    if (!rows) return 1;
    int k = 0;
    for (int i = 0; i < n; i++) {
        wsosd_batch_item it;
        if (!wsosd_batch_get(g_app.batch, i, &it) || !it.checked) continue;
        int done = it.state == WSOSD_JOB_DONE;
        int exists = (it.state == WSOSD_JOB_PENDING || it.state == WSOSD_JOB_CANCELLED ||
                      it.state == WSOSD_JOB_FAILED) && it.out[0] && wsosd_file_size(it.out) > 0;
        if (done || exists) rows[k++] = i;
    }
    if (!k) {
        free(rows);
        return 1;
    }

    /* текст: до 4 файлів з описом і параметрами */
    char body[4096];
    int len = 0;
    for (int j = 0; j < k && j < 4; j++) {
        wsosd_batch_item it;
        wsosd_batch_get(g_app.batch, rows[j], &it);
        char sum[256], params[512];
        wsosd_media_summary(it.out, sum, sizeof(sum), params, sizeof(params));
        len += snprintf(body + len, sizeof(body) - (size_t)len, "%s%s\n%s", j ? "\n\n" : "",
                        wsosd_path_basename(it.out), sum[0] ? sum : T(S_ALREADY_EXISTS));
        if (params[0]) {
            /* "wsosd 0.3.0; кодер …" — без назви програми */
            const char *p = strchr(params, ';');
            len += snprintf(body + len, sizeof(body) - (size_t)len, "\n%s: %s", T(S_PARAMS), p ? p + 2 : params);
        }
        if (len >= (int)sizeof(body) - 1) break;
    }
    if (k > 4 && len < (int)sizeof(body) - 64) {
        char more[64];
        snprintf(more, sizeof(more), T(S_ALREADY_MORE), k - 4);
        len += snprintf(body + len, sizeof(body) - (size_t)len, "\n\n%s", more);
    }

    int choice = IDCANCEL;
    wchar_t *wtitle = u8_to_w(T(S_ALREADY_TITLE)), *wmain = u8_to_w(T(k == 1 ? S_ALREADY_ONE : S_ALREADY_TEXT));
    wchar_t *wbody = u8_to_w(body), *wre = u8_to_w(T(S_BTN_RERENDER)), *wskip = u8_to_w(T(S_BTN_SKIP));
    task_dialog_fn td = (task_dialog_fn)(void *)GetProcAddress(GetModuleHandleW(L"comctl32.dll"), "TaskDialogIndirect");
    if (td && wtitle && wmain && wbody && wre && wskip) {
        TASKDIALOG_BUTTON btns[2] = {{BTN_RERENDER, wre}, {BTN_SKIP, wskip}};
        TASKDIALOGCONFIG c;
        memset(&c, 0, sizeof(c));
        c.cbSize = sizeof(c);
        c.hwndParent = g_app.hwnd;
        c.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        c.pszWindowTitle = wtitle;
        c.pszMainIcon = TD_INFORMATION_ICON;
        c.pszMainInstruction = wmain;
        c.pszContent = wbody;
        c.cButtons = 2;
        c.pButtons = btns;
        c.nDefaultButton = BTN_SKIP;
        if (FAILED(td(&c, &choice, NULL, NULL))) choice = IDCANCEL;
    } else {
        /* запасний варіант: Так — перерендерити, Ні — пропустити */
        char msg[4400];
        snprintf(msg, sizeof(msg), "%s\n\n%s\n\n%s — %s\n%s — %s", T(k == 1 ? S_ALREADY_ONE : S_ALREADY_TEXT), body,
                 "Так / Yes", T(S_M_RERENDER), "Ні / No", T(S_BTN_SKIP));
        wchar_t *w = u8_to_w(msg);
        int r = MessageBoxW(g_app.hwnd, w, wtitle, MB_YESNOCANCEL | MB_ICONINFORMATION | MB_DEFBUTTON2);
        free(w);
        choice = r == IDYES ? BTN_RERENDER : (r == IDNO ? BTN_SKIP : IDCANCEL);
    }
    free(wtitle);
    free(wmain);
    free(wbody);
    free(wre);
    free(wskip);

    if (choice == BTN_RERENDER) {
        for (int j = 0; j < k; j++) wsosd_batch_reset(g_app.batch, rows[j]);
    } else if (choice == BTN_SKIP) {
        for (int j = 0; j < k; j++) {
            wsosd_batch_item it;
            if (wsosd_batch_get(g_app.batch, rows[j], &it) && it.state != WSOSD_JOB_DONE)
                wsosd_batch_set_state(g_app.batch, rows[j], WSOSD_JOB_SKIPPED, T(S_ALREADY_EXISTS));
        }
    }
    free(rows);
    queue_refresh(0);
    return choice == BTN_RERENDER || choice == BTN_SKIP;
}
