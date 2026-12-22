/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/* Спільні оголошення рідного Win32-інтерфейсу wsosd. */
#ifndef WSOSD_APP_H
#define WSOSD_APP_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>

#include "wsosd/wsosd.h"
#include "i18n.h"

/* власні повідомлення вікна */
#define WM_APP_PREVIEW   (WM_APP + 1)   /* фоновий потік намалював кадр перегляду */
#define WM_APP_ENCODERS  (WM_APP + 2)   /* перевірку кодерів завершено           */
#define WM_APP_THUMBS    (WM_APP + 3)   /* мініатюри для стрічки підрізки готові */
#define WM_APP_FITCOLS   (WM_APP + 5)   /* підігнати останню колонку черги */
#define WM_APP_UPDATE    (WM_APP + 4)   /* оновлення: wp 0 — перевірено, 1 — прогрес, 2 — завантажено */

/* ідентифікатори елементів */
enum {
    ID_ADD_FILES = 100, ID_CHECK_ALL = 199, ID_ADD_FOLDER = 101, ID_QUEUE, ID_REMOVE, ID_CLEAR_DONE, ID_OUT_DIR, ID_OUT_BROWSE,
    ID_JOBS, ID_JOBS_SPIN, ID_TOTAL, ID_START, ID_STATUS, ID_JOBS_LABEL,

    ID_PREVIEW = 200, ID_TIME, ID_TIME_LABEL, ID_MASK_EDIT, ID_MASK_CLEAR, ID_INFO,
    ID_TELEMETRY, ID_RANGE_START, ID_RANGE_END, ID_RANGE_CLEAR, ID_RANGE_LABEL, ID_FAST_OSD, ID_SHOT, ID_MASK_BLUR, ID_PLAY,

    ID_SET_LANG = 320, ID_SET_THEME,   /* вікно налаштувань */
    ID_GEAR = 300, ID_FONT, ID_FONT_FILE, ID_FONT_FOLDER, ID_FONT_LABEL,
    ID_FONT_AUTO, ID_FONT_BF, ID_FONT_INAV, ID_FONT_ARDU,   /* вбудовані шрифти, у цьому порядку */
    ID_FONT_OTHER = 1120,     /* інші прошивки (список) */

    /* контекстне меню черги */
    ID_M_OPEN = 900, ID_M_SHOW, ID_M_RENAME, ID_M_PROPS, ID_M_META, ID_M_DELETE, ID_M_REMOVE, ID_M_CHECK_ALL, ID_M_UNCHECK_ALL,
    ID_M_RERENDER, ID_M_WHATSAPP, ID_M_SIGNAL, ID_M_COPY_FILE, ID_M_MASK_ALL,
    /* меню-шестерня */
    ID_M_LANG0 = 950, ID_M_LANG1, ID_M_THEME0 = 960, ID_M_THEME1, ID_M_THEME2,

    /* вкладка «Лого» */
    ID_LOGO_ON = 1000, ID_LOGO_PATH, ID_LOGO_BROWSE, ID_LOGO_CLEAR, ID_LOGO_OPACITY, ID_LOGO_OPACITY_VAL,
    ID_LOGO_SIZE, ID_LOGO_SIZE_VAL, ID_LOGO_MARGIN, ID_LOGO_MARGIN_VAL, ID_LOGO_POS, ID_LOGO_BLEND,

    /* заставки (вкладка «Вихід») */
    ID_UPD_CHECK = 1200, ID_UPD_AUTO, ID_UPD_STATUS, ID_HK_KEYS, ID_HK_DESC, ID_GUIDE, ID_LICENSES,   /* вкладка «Довідка» */
    ID_INTRO = 1100, ID_INTRO_BROWSE, ID_INTRO_CLEAR, ID_OUTRO, ID_OUTRO_BROWSE, ID_OUTRO_CLEAR, ID_BY_DATE,
    ID_TRANS = 1110, ID_TRANS_S, ID_TRANS_OUT,
    ID_TRANS_IN0 = 1130, ID_TRANS_OUT0 = 1134,   /* значки переходів: +0 без, +1 наплив, +2 чорний, +3 білий */

    /* стрічка підрізки */
    ID_TRIM = 1200,
    ID_TAB_HOME = 349, ID_TAB0 = 350,   /* ID_TAB0 .. ID_TAB0 + N_TABS - 1 — кнопки вкладок */

    /* вкладка «Кодування» */
    ID_ENCODER = 400, ID_DEVICE, ID_CODEC, ID_ENC_INFO, ID_RATE_Q, ID_RATE_B, ID_QUALITY, ID_QUALITY_SPIN, ID_BITRATE, ID_BITRATE_SPIN,
    ID_PRESET, ID_HEIGHT, ID_HWDEC, ID_AUDIO, ID_MODE_OVERLAY, ID_MODE_ALPHA, ID_MODE_CHROMA,
    ID_CHROMA,

    /* вкладка «OSD» */
    ID_OSD_ON = 500, ID_OFF_X, ID_OFF_X_SPIN, ID_OFF_Y, ID_OFF_Y_SPIN, ID_OSD_SCALE, ID_DELAY,
    ID_DELAY_SPIN, ID_SPEED, ID_CENTER, ID_RESET_TIME,

    /* вкладка «SRT» */
    ID_SRT_ON = 600, ID_SRT_F0, ID_SRT_F1, ID_SRT_F2, ID_SRT_F3, ID_SRT_F4, ID_SRT_F5, ID_SRT_F6,
    ID_SRT_X, ID_SRT_Y, ID_SRT_SCALE, ID_SRT_ALIGN,

    /* вкладка «Стиснення» */
    ID_FIT = 700, ID_P10, ID_P25, ID_P50, ID_P100, ID_SIZE_MB, ID_MAX_FPS, ID_KEEP_FULL, ID_PFULL, ID_FPS_LABEL,

    /* вкладка «Вихід» */
    ID_SUFFIX = 800, ID_CONTAINER, ID_OPEN_RESULT
};

#define N_TABS 8           /* панелі; усі, крім «Стиснення», — у вікні «Налаштування» */
enum { TAB_ENCODING = 0, TAB_OSD, TAB_SRT, TAB_LOGO, TAB_COMPRESS, TAB_OUTPUT, TAB_INTRO, TAB_HELP };
#define N_VTABS 7          /* вкладки вікна налаштувань: Кодування, OSD, SRT, Лого, Заставка, Вихід, Довідка */
extern const int k_vtabs[N_VTABS];
#define MAX_CTRLS 180

/* режими теми */
enum { THEME_SYSTEM = 0, THEME_LIGHT = 1, THEME_DARK = 2 };

/* позначки в GWLP_USERDATA елемента: як його малювати */
#define CTRL_KIND_MASK 0x0F
#define CTRL_NORMAL 0
#define CTRL_PRIMARY 1      /* головна кнопка (акцентний колір) */
#define CTRL_TAB 2          /* кнопка-вкладка                   */
#define CTRL_TAB_ON 3       /* активна вкладка                  */
#define CTRL_FONTBTN 4      /* кнопка вбудованого шрифту        */
#define CTRL_FONTBTN_ON 5   /* вибраний вбудований шрифт        */
#define CTRL_GEAR 6         /* кнопка-шестерня (налаштування)   */
#define CTRL_START 7        /* «Старт» — зелена                 */
#define CTRL_STOP 8         /* «Стоп» — червона                 */
#define CTRL_TOPTAB 9       /* вкладка верхньої панелі          */
#define CTRL_TOPTAB_ON 10   /* активна вкладка верхньої панелі  */
#define CTRL_HOME 11        /* «Головна» верхньої панелі        */
#define CTRL_HOME_ON 12     /* «Головна» активна (зелена)       */
#define PLAY_TIMER_ID 7702 /* таймер відтворення перегляду */
#define CTRL_PLAY 13        /* «Грати»/«Пауза» біля стрічки     */
#define CTRL_TRANS 14       /* значок переходу (вид — у CTRL_ICON_SHIFT) */
#define CTRL_TRANS_ON 15    /* вибраний значок переходу         */
#define TOPBAR_H 42         /* висота верхньої панелі, DIP      */
#define PANEL_W 520         /* ширина панелі налаштувань, DIP   */
#define CTRL_DIM 0x10       /* приглушений текст (підказки)     */
#define CTRL_ICON_SHIFT 8   /* номер значка (0 авто, 1 BF, 2 INAV, 3 ArduPilot) */

typedef struct {
    int dark;
    COLORREF bg, panel, text, text_dim, edit_bg, border, btn, btn_down, accent, accent_text, sel;
    HBRUSH b_bg, b_panel, b_edit, b_btn, b_border, b_accent;
} theme_t;

extern theme_t g_theme;

/* опис одного елемента: батьківська панель, координати в DIP (1/96 дюйма) */
typedef struct {
    HWND hwnd;
    int panel;            /* -1 = головне вікно; 0..N_TABS-1 = вкладка */
    int x, y, w, h;       /* для вкладок — відносно області вкладки   */
    wsosd_str text;       /* S_COUNT = без перекладного тексту        */
} ctrl_t;

typedef struct {
    HWND hwnd;            /* головне вікно */
    HINSTANCE inst;
    UINT dpi;
    HFONT font, font_bold;

    ctrl_t ctrls[MAX_CTRLS];
    int n_ctrls;
    int cur_tab;
    HWND tabs[N_VTABS];   /* кнопки вкладок */
    HWND settings_wnd;    /* вікно налаштувань (шестерня) */
    HWND panels[N_TABS];  /* дочірні вікна вкладок */
    HWND list, status, start, total, preview, time_bar;
    int total_pos;        /* 0..1000 для індикатора прогресу */
    int theme_mode;       /* THEME_* */
    int fast_osd;         /* швидкий перегляд: лише OSD, без декодування відео */
    int font_builtin;     /* 0..3: який вбудований шрифт вибрано (Авто/BF/INAV/ArduPilot) */
    int editing;          /* 1 = у черзі редагується ім'я файлу */

    wsosd_settings s;
    char font_path[1024];
    char out_dir[1024];
    int jobs;
    int lang;
    float target_mb;      /* (застаріле) колишній єдиний розмір стиснення */
    int fit;              /* «Стиснення для надсилання» увімкнено */
    int size_mask;        /* вибрані розміри: біти 0..3 — 10/25/50/100 МБ, біт 4 — Full */
    float custom_mb;      /* свій розмір, МБ (0 — немає) */
    int mask_edit;
    int upd_auto;         /* перевіряти оновлення під час запуску */
    long long upd_last;   /* коли перевіряли востаннє (time_t) */
    char upd_skip[64];    /* версія, від якої користувач відмовився */
    int updating_ui;      /* 1 = заповнюємо елементи, не реагуємо на зміни */

    wsosd_batch *batch;
    wsosd_encoder_info enc[64];
    int n_enc;
    int enc_ready;

    int sel;              /* вибране завдання в черзі */
    char status_text[512];

    /* для автоматичних перевірок */
    const char *shot_path;
    int autostart, shot_after_done, shot_tab, ticks;
    int shot_demo;
    int blur_demo;
    int play_demo;
    int mask_off;         /* у вибраного файлу комірки вимкнені */
    int eye_demo;
    int menu_demo;            /* відкрити контекстне меню черги (для знімка) */
    const char *rename_to;    /* перейменувати перше завдання (перевірка)    */
    int menu_open;            /* відкрите меню (для знімка під час перевірки) */
    int gear_demo;            /* відкрити меню-шестерню (для знімка)          */
    int shot_force;           /* знімок у заданий час, навіть якщо рендер ще йде */
    int shot_delay;           /* затримка знімка, у тактах таймера (250 мс) */
    int rerender_demo;        /* показати вікно «вже відрендерено» (знімок)  */
} app_t;

extern app_t g_app;

/* win_util.c */
wchar_t *u8_to_w(const char *s);            /* free() */
char    *w_to_u8(const wchar_t *w);          /* free() */
void     set_text_u8(HWND h, const char *s);
void     get_text_u8(HWND h, char *buf, size_t n);
int      dpi_scale(int v);
UINT     window_dpi(HWND h);
void     make_fonts(void);
int      pick_files(HWND owner, char ***out, int *count);     /* відео/OSD, кілька файлів */
int      pick_folder(HWND owner, const char *title, char *out, size_t n);
int      pick_png(HWND owner, char *out, size_t n);
int      pick_file(HWND owner, const char *title, const char *filter_name, const wchar_t *patterns, char *out, size_t n);
void     free_paths(char **p, int n);
void     appdata_path(const char *name, char *out, size_t n);
void     show_in_explorer(const char *path);
int      save_window_bmp(HWND h, const char *path);
double   parse_double(const char *s, double def);

/* win_theme.c */
void    theme_apply(int mode);
void    theme_control(HWND h);
int     theme_system_is_dark(void);
HBRUSH  theme_ctlcolor(UINT msg, HDC dc, HWND ctl, int on_panel);
void    theme_draw_button(const DRAWITEMSTRUCT *di, int on_panel);
void    theme_draw_progress(const DRAWITEMSTRUCT *di, int value_1000);
void    theme_draw_header(const DRAWITEMSTRUCT *di);
LRESULT theme_trackbar_customdraw(NMCUSTOMDRAW *cd);

/* win_settings.c */
void settings_create(void);
void settings_apply_texts(void);
void settings_to_ui(void);
void settings_from_ui(void);
void settings_fill_encoders(void);
void settings_show_tab(int tab);
void trans_buttons_update(void);          /* підсвітити вибрані значки переходів */          /* -1 — «Головна» (панель налаштувань схована) */
wchar_t topbar_glyph(int id);             /* win_setwnd.c */
int  topbar_layout(int width);
void settings_on_scroll(HWND bar);
void normalize_sizes(void);
void compute_sizes(wsosd_settings *s);   /* вибрані розміри стиснення -> s */
LRESULT settings_command(HWND h, WPARAM wp, LPARAM lp);

/* win_preview.c */
void preview_register_class(HINSTANCE inst);
void preview_start_thread(void);
void preview_stop_thread(void);
void preview_select(int index);           /* вибір завдання в черзі */
void preview_request(void);               /* налаштування або час змінилися */
void preview_release(void);
void preview_screenshot(void);
void preview_toast(const char *u8);
void preview_play(int on);                /* відтворення перегляду: 1 — грати, 0 — пауза */
void preview_play_toggle(void);
int  preview_playing(void);
void preview_play_tick(void);             /* крок відтворення (таймер головного вікна) */
void mask_load(int index);                /* win_main.c: маска вибраного файлу -> g_app.s.mask */
void mask_store(void);                    /* комірки змінено: «око» вибраного файлу — увімкнути */
int  mask_any(void);
int  queue_check_state(void);
void draw_check_box(HDC dc, int x, int y, int st);
void header_draw_eye(HDC dc, const RECT *col);
int  queue_eye_state(void);
int  queue_label_left(void);
void queue_eye_all(void);             /* 0 — нічого не позначено, 1 — частина, 2 — усі */       /* спливне повідомлення над кадром на 3 с */            /* кадр з OSD у PNG + у буфер обміну */               /* відпустити файли вибраного відео */
void preview_on_result(void);             /* WM_APP_PREVIEW */
void preview_seek(double t);              /* перейти до моменту t, с */
void preview_on_thumbs(LPARAM lp);        /* WM_APP_THUMBS */
void preview_step(double seconds);        /* перемотати на ±секунди */
double preview_time(void);
double preview_duration(void);
void preview_update_range(void);          /* показати відрізок вибраного завдання на повзунку */
const char *preview_info(void);

/* win_setwnd.c — вікно налаштувань (мова, вигляд, кодування) */
void setwnd_create(void);
void setwnd_show(void);
void setwnd_texts(void);

/* win_trim.c — стрічка підрізки з кадрами */
void trim_register_class(HINSTANCE inst);
void trim_set(double dur, double t, double a, double b);
void trim_set_time(double t);
void trim_set_thumbs(const uint8_t *rgba, int tw, int th, int n);
int  trim_dragging(void);
void on_trim_range(double a, double b, int final);   /* win_main.c: ручки перетягнуто */
HWND ctl(int id);                                    /* win_main.c: елемент за id (вікно або вкладки) */

/* win_queue.c — дії з файлами в черзі */
void    queue_context_menu(int row, int x, int y);   /* x, y — екранні; -1 = біля рядка */
void    queue_menu_command(int id);
void    queue_on_item_changed(const NMLISTVIEW *lv);
LRESULT queue_on_label_edit(NMHDR *nh);
void    queue_check_all(int on);
void    queue_on_key(WORD vk);
int     queue_rename(int row, const char *new_name);
int     queue_confirm_rerender(void);   /* 0 — користувач скасував старт */

/* win_main.c */
HWND add_ctrl(int panel, const wchar_t *cls, wsosd_str text, DWORD style, int id, int x, int y, int w, int h);
void set_kind(HWND h, LONG_PTR kind);   /* CTRL_* */
void fmt_time(double t, char *buf, size_t n, int frac);
void layout(void);
void set_status(const char *msg);
void open_guide(void);
void open_licenses(void);                 /* win_main.c: папка app\licenses */                    /* win_main.c: інструкція в браузері */
void encoders_probe_start(void);          /* win_main.c */
void update_check(int manual);            /* win_update.c */
void update_auto(void);
void update_on_message(WPARAM wp, LPARAM lp);
int  update_install_local(const char *zip);
void queue_refresh(int force);

#endif
