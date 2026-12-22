/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2025–2026 NFKIYVHX — UA_OSD */
/*
 * wsosd — накладання OSD для Walksnail Avatar HD
 * Публічний API бібліотеки-ядра.
 */
#ifndef WSOSD_H
#define WSOSD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WSOSD_VERSION_STRING "0.4.21"
#define WSOSD_VERSION_STRING_W L"0.4.21"
#define WSOSD_APP_NAME "UA_OSD"
#define WSOSD_AUTHOR "NFKIYVHX"

/* ------------------------------------------------------------------ */
/*  Файл OSD (.osd)                                                    */
/* ------------------------------------------------------------------ */

#define WSOSD_GRID_W 53
#define WSOSD_GRID_H 20
#define WSOSD_CELLS (WSOSD_GRID_W * WSOSD_GRID_H)

typedef enum {
    WSOSD_FC_UNKNOWN = 0,
    WSOSD_FC_BETAFLIGHT,
    WSOSD_FC_INAV,
    WSOSD_FC_ARDUPILOT,
    WSOSD_FC_KISS,
    WSOSD_FC_KISS_ULTRA,
    WSOSD_FC_EMUFLIGHT,     /* форки Betaflight — та сама таблиця символів */
    WSOSD_FC_ROTORFLIGHT,
    WSOSD_FC_QUICKSILVER,
    WSOSD_FC_PX4
} wsosd_fc;

typedef struct {
    uint32_t time_ms;               /* час від початку запису */
    uint16_t cells[WSOSD_CELLS];    /* номер символу в кожній комірці, по рядках */
} wsosd_osd_frame;

typedef struct {
    wsosd_fc fc;
    char fc_tag[5];                 /* 4-символьна мітка із заголовка як є */
    wsosd_fc symbols;               /* чия таблиця символів насправді (ArduPilot може слати
                                       символи Betaflight) — за нею «Авто» вибирає шрифт */
    uint32_t frame_count;
    uint32_t duration_ms;
    wsosd_osd_frame *frames;
} wsosd_osd_file;

int  wsosd_osd_load(const char *path, wsosd_osd_file *out, char *err, size_t errlen);
void wsosd_osd_free(wsosd_osd_file *f);
const char *wsosd_fc_name(wsosd_fc fc);
/* Визначає таблицю символів за тим, які символи вживаються (див. symbols). */
wsosd_fc wsosd_osd_detect_symbols(const wsosd_osd_file *f);

/* ------------------------------------------------------------------ */
/*  Файл SRT (.srt)                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    double start_s, end_s;
    int has_data;
    int signal, channel;
    int flight_time_s;
    float sky_bat_v, ground_bat_v;
    int latency_ms;
    float bitrate_mbps;
    int distance_m;
} wsosd_srt_entry;

typedef struct {
    size_t count;
    wsosd_srt_entry *entries;
} wsosd_srt_file;

int  wsosd_srt_load(const char *path, wsosd_srt_file *out, char *err, size_t errlen);
void wsosd_srt_free(wsosd_srt_file *f);

/* поля SRT, які можна малювати (бітова маска) */
enum {
    WSOSD_SRT_TIME     = 1 << 0,
    WSOSD_SRT_SBAT     = 1 << 1,
    WSOSD_SRT_GBAT     = 1 << 2,
    WSOSD_SRT_SIGNAL   = 1 << 3,
    WSOSD_SRT_LATENCY  = 1 << 4,
    WSOSD_SRT_BITRATE  = 1 << 5,
    WSOSD_SRT_DISTANCE = 1 << 6,
    WSOSD_SRT_ALL      = 0x7F
};

/* Формує текст великими літерами з вибраних полів запису. */
size_t wsosd_srt_format(const wsosd_srt_entry *e, unsigned fields, char *buf, size_t buflen);

/* ------------------------------------------------------------------ */
/*  Шрифт (PNG-аркуш символів)                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    int char_w, char_h;     /* розмір символу у вихідному зображенні */
    int pages;              /* 1..4 стовпці символів */
    int per_page;           /* символів у стовпці (кратно 256) */
    int count;              /* pages * per_page */
    uint8_t *rgba;          /* count * char_w * char_h * 4, звичайна (непомножена) альфа */
} wsosd_font;

int  wsosd_font_load(const char *path, wsosd_font *out, char *err, size_t errlen);
void wsosd_font_free(wsosd_font *f);

/* Якщо path — папка, вибирає в ній шрифт, у якого висота символу найближча
 * до target_char_h (бажано не менша). Результат записується в out. */
int  wsosd_font_resolve(const char *path, int target_char_h, char *out, size_t outlen);

/* Вбудовані шрифти: замість шляху — "builtin:auto" (за типом польотного контролера
 * з .osd), "builtin:betaflight", "builtin:inav", "builtin:ardupilot", "builtin:kiss".
 * Порожній шлях означає те саме, що "builtin:auto". */
#define WSOSD_FONT_AUTO "builtin:auto"
int  wsosd_font_resolve_fc(const char *path, int target_char_h, wsosd_fc fc, char *out, size_t outlen);
int  wsosd_font_is_builtin(const char *path);
/* людська назва шрифту: «вбудований Betaflight 36×54» або ім'я файлу */
void wsosd_font_describe(const char *resolved, char *out, size_t outlen);

/* ------------------------------------------------------------------ */
/*  Налаштування рендеру                                               */
/* ------------------------------------------------------------------ */

typedef enum {
    WSOSD_MODE_OVERLAY = 0,     /* OSD вшитий у відео DVR                */
    WSOSD_MODE_ALPHA,           /* лише OSD, прозорий фон               */
    WSOSD_MODE_CHROMA           /* лише OSD, суцільний фон-хромакей     */
} wsosd_mode;

typedef enum {
    WSOSD_DEVICE_AUTO = 0,      /* відеокарта, якщо є; інакше процесор   */
    WSOSD_DEVICE_GPU,           /* лише відеокарта (NVENC / QSV / AMF)    */
    WSOSD_DEVICE_CPU            /* лише процесор (x264 / x265 / SVT-AV1)  */
} wsosd_device;

typedef enum {
    WSOSD_CODEC_H264 = 0,
    WSOSD_CODEC_HEVC,
    WSOSD_CODEC_AV1
} wsosd_codec;

typedef enum {
    WSOSD_RATE_QUALITY = 0,     /* CRF / CQ / ICQ — постійна якість     */
    WSOSD_RATE_BITRATE          /* цільовий середній бітрейт            */
} wsosd_rate_mode;

typedef struct {
    /* кодування */
    char encoder[32];           /* "auto" (= за пристроєм і кодеком) або назва кодера FFmpeg */
    wsosd_device device;        /* де кодувати й декодувати             */
    wsosd_codec codec;          /* який кодек, коли encoder = "auto"    */
    wsosd_rate_mode rate_mode;
    int quality;                /* значення CRF/CQ, 0..51 (менше = краще) */
    int bitrate_kbps;
    char preset[16];            /* "" = типовий для кодера             */
    int hw_decode;              /* пробувати апаратне декодування       */
    int out_height;             /* 0 = як у джерела, інакше масштабувати (парне) */
    int copy_audio;
    wsosd_mode mode;
    uint8_t chroma_rgb[3];
    int alpha_fps;              /* кадр/с для «лише OSD», якщо відео немає */

    /* OSD */
    int osd_enable;
    int osd_offset_x, osd_offset_y;   /* пікселі, додаються після центрування */
    float osd_scale;                  /* 1.0 = розмір автоматично з висоти   */
    int osd_time_offset_ms;           /* додатне = OSD пізніше               */
    float osd_speed;                  /* множник часових міток OSD          */
    uint8_t mask[WSOSD_CELLS];        /* 1 = сховати цю комірку             */
    int mask_blur;                    /* 1 = ще й розмити відео в прихованих комірках
                                         (для відео з уже вшитим OSD, напр. аналог через SDR) */

    /* SRT */
    int srt_enable;
    unsigned srt_fields;
    float srt_x, srt_y;               /* позиція у % від розміру кадру      */
    float srt_scale;                  /* розмір символу відносно комірки OSD */
    int srt_align;                    /* 0 — рядок від X праворуч, 1 — X посередині рядка, 2 — X справа */

    /* імена вихідних файлів у пакетному режимі */
    char out_suffix[32];
    char out_ext[8];                  /* "" = вибрати за кодером           */
    int out_by_date;                  /* результати в підпапки за датою запису: «дд.мм.рр» */

    /* стиснення для надсилання */
    int target_kb;                    /* 0 = вимкнено; інакше розмір файлу, КБ (1 КБ = 1000 байт) */
    int max_fps;                      /* 0 = як у джерела; інакше не більше стількох кадр/с */
    int keep_full;                    /* зі стисненням: зберегти ще й файл без обмеження розміру */
    /* кілька розмірів за один запуск: кБ, 0 — повний розмір. Якщо n_sizes > 0, target_kb —
       найменший ненульовий із них (від нього ім'я основного результату) */
    int sizes_kb[8];
    int n_sizes;

    /* лого: PNG, JPG, GIF (і анімований), PSD, BMP, TGA, SVG; прозорість зберігається */
    int logo_enable;
    char logo_path[1024];
    int logo_opacity;                 /* 0..100, % непрозорості                   */
    int logo_size;                    /* висота лого, % від висоти кадру (1..100) */
    int logo_pos;                     /* WSOSD_LOGO_*                              */
    int logo_margin;                  /* відступ від краю, % від висоти кадру      */
    int logo_blend;                   /* WSOSD_BLEND_*: як лого змішується з кадром */

    /* заставки: вставляються перед відео і після нього, усе склеюється в один файл */
    char intro_path[1024];
    char outro_path[1024];
    int join_transition;        /* перехід заставка на початку -> відео: WSOSD_TRANS_* */
    int join_transition_out;    /* перехід відео -> заставка в кінці */
    float join_transition_s;    /* тривалість переходу, с */
} wsosd_settings;

enum { WSOSD_LOGO_TL = 0, WSOSD_LOGO_TR, WSOSD_LOGO_BL, WSOSD_LOGO_BR, WSOSD_LOGO_CENTER };
/* режими накладання лого (як у графічних редакторах) */
enum { WSOSD_BLEND_NORMAL = 0, WSOSD_BLEND_MULTIPLY, WSOSD_BLEND_SCREEN, WSOSD_BLEND_OVERLAY, WSOSD_BLEND_DIFFERENCE,
       WSOSD_BLEND_INVERT, WSOSD_BLEND_LIGHTEN, WSOSD_BLEND_DARKEN, WSOSD_BLEND_ADD, WSOSD_BLEND_COUNT };
/* переходи між заставками й основним відео */
enum { WSOSD_TRANS_NONE = 0, WSOSD_TRANS_DISSOLVE, WSOSD_TRANS_BLACK, WSOSD_TRANS_WHITE };
#define WSOSD_MAX_SIZES 8
enum { WSOSD_ALIGN_LEFT = 0, WSOSD_ALIGN_CENTER, WSOSD_ALIGN_RIGHT };

void wsosd_settings_default(wsosd_settings *s);
int  wsosd_settings_save(const wsosd_settings *s, const char *path);
int  wsosd_settings_load(wsosd_settings *s, const char *path);

/* ------------------------------------------------------------------ */
/*  Кодери                                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *name;           /* назва кодера у FFmpeg                */
    const char *label;          /* зрозуміла людині назва              */
    int hardware;
    int alpha;                  /* підтримує альфа-канал               */
} wsosd_encoder_info;

/* Заповнює `out` кодерами, які є в підключеній збірці FFmpeg і які wsosd
 * вміє налаштовувати. Якщо probe != 0, апаратні кодери пробно відкриваються,
 * щоб повернути лише робочі (повільніше, ~100 мс на кожен). */
int wsosd_encoders_list(wsosd_encoder_info *out, int max, int probe);
const char *wsosd_encoder_auto(int probe);
/* Кодер для пристрою й кодека; NULL, якщо на цьому ПК такого немає
 * (наприклад, вибрано відеокарту, а апаратного кодера H.265 немає). */
const char *wsosd_encoder_pick(wsosd_device device, wsosd_codec codec, int probe);
const char *wsosd_codec_name(wsosd_codec codec);

/* ------------------------------------------------------------------ */
/*  Рендер одного завдання                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    double progress;            /* 0..1                                   */
    double fps;                 /* швидкість обробки, кадр/с           */
    double speed;               /* у скільки разів швидше за реальний час */
    int64_t frames_done;
    int64_t frames_total;       /* оцінка, може бути 0                 */
    /* секунди реальної роботи кожного етапу конвеєра (у фінальному звіті) */
    double busy_decode, busy_overlay, busy_encode;
    double elapsed;             /* час, що минув                       */
    /* що реально кодується (видно після першого кадру) */
    int out_w, out_h;
    double out_fps;
    int video_kbps;             /* 0 = режим постійної якості            */
    int attempt;                /* 1 = перша спроба; >1 = повтор, бо файл перевищив розмір */
    char encoder[32];           /* яким кодером реально кодується (напр. h264_nvenc, libx264) */
} wsosd_progress;

typedef void (*wsosd_progress_cb)(void *user, const wsosd_progress *p);

typedef struct {
    const char *video_path;     /* може бути NULL для режимів «лише OSD» */
    const char *osd_path;       /* може бути NULL                      */
    const char *srt_path;       /* може бути NULL                      */
    const char *font_path;      /* файл або папка                      */
    const char *out_path;
    const wsosd_settings *settings;
    wsosd_progress_cb progress;
    void *user;
    volatile int *cancel;       /* ненульове значення = скасувати     */
    double max_seconds;         /* > 0: кінець відрізка — секунда відео, на якій зупинитися */
    double start_seconds;       /* > 0: початок відрізка — з якої секунди відео починати  */
} wsosd_job;

/* Передати як out_path, щоб нікуди не писати результат (заміри швидкості). */
#define WSOSD_NULL_OUTPUT "null:"

/* Декодує відео (до max_seconds, 0 = усе) без кодування.
 * hw: 0 = CPU, 1 = пробувати апаратне декодування. У hw_used — назва API або "cpu". */
int wsosd_bench_decode(const char *video, int hw, double max_seconds, double *fps,
                       char *hw_used, size_t hw_len, char *err, size_t errlen);

/* Повертає 0 при успіху, 1 якщо скасовано, <0 при помилці (текст у err). */
int wsosd_render(const wsosd_job *job, char *err, size_t errlen);

/* ------------------------------------------------------------------ */
/*  Попередній перегляд                                                */
/* ------------------------------------------------------------------ */

typedef struct wsosd_preview wsosd_preview;

wsosd_preview *wsosd_preview_open(const char *video_path, char *err, size_t errlen);
void   wsosd_preview_close(wsosd_preview *p);
double wsosd_preview_duration(const wsosd_preview *p);
void   wsosd_preview_size(const wsosd_preview *p, int *w, int *h);
/* Декодує кадр на time_s (кешує, якщо не змінився), малює OSD/SRT із заданими
 * налаштуваннями і пише пікселі RGBA (w*h*4) у rgba. OSD/SRT/шрифт можуть бути
 * NULL. Розмір результату відповідає settings->out_height. */
int wsosd_preview_render(wsosd_preview *p, double time_s,
                         const wsosd_settings *s,
                         const wsosd_osd_file *osd, const wsosd_srt_file *srt,
                         const char *font_path,
                         uint8_t *rgba, int *w, int *h,
                         char *err, size_t errlen);
/* Те саме; osd_only = 1 — без декодування відео: OSD/SRT на сірому тлі (миттєвий пошук). */
int wsosd_preview_render_ex(wsosd_preview *p, double time_s, const wsosd_settings *s,
                            const wsosd_osd_file *osd, const wsosd_srt_file *srt,
                            const char *font_path, int osd_only, uint8_t *rgba, int *w, int *h,
                            char *err, size_t errlen);

/* ------------------------------------------------------------------ */
/*  Пакетна черга                                                      */
/* ------------------------------------------------------------------ */

/* Коротке зведення про політ — щоб швидко знайти потрібний запис у черзі. */
typedef struct {
    int64_t file_time;          /* час запису файлу (Unix-секунди, UTC), 0 = невідомо */
    double duration_s;          /* тривалість, 0 = невідомо                */
    int max_distance_m;         /* найбільша відстань із SRT, -1 = немає   */
    float min_sky_v;            /* найменша напруга батареї VTX, 0 = немає */
    int max_flight_time_s;      /* «час польоту» з SRT, -1 = немає         */
    char fc[16];                /* польотний контролер з .osd              */
} wsosd_flight_info;

/* Швидко, без декодування відео: OSD читається лише по двох кадрах, SRT — повністю. */
void wsosd_flight_info_get(const char *video, const char *osd, const char *srt, wsosd_flight_info *out);

typedef enum {
    WSOSD_JOB_PENDING = 0,
    WSOSD_JOB_RUNNING,
    WSOSD_JOB_DONE,
    WSOSD_JOB_FAILED,
    WSOSD_JOB_CANCELLED,
    WSOSD_JOB_SKIPPED
} wsosd_job_state;

typedef struct {
    char video[1024];
    char osd[1024];
    char srt[1024];
    char out[1024];
    wsosd_job_state state;
    wsosd_progress progress;
    char message[256];
    double seconds;             /* тривалість завершеного завдання     */
    double start_s, end_s;      /* відрізок для обробки; 0 = від початку / до кінця */
    wsosd_flight_info info;     /* зведення про політ (заповнюється під час додавання) */
    int checked;                /* 1 = обробляти; непозначені завдання пропускаються */
    char out_full[1024];        /* результат повного розміру (якщо зроблено разом зі стиснутими) */
    char outs[8][1024];         /* усі результати завдання */
    int n_outs;
    int own_mask;               /* 1 = у файлу свої приховані комірки (інакше — з налаштувань) */
    int mask_blur;              /* розмивати приховані комірки на відео (вшитий OSD) */
    int mask_off;               /* 1 = комірки збережені, але вимкнені («око» закрите) */
    uint8_t mask[WSOSD_CELLS];
} wsosd_batch_item;

typedef struct wsosd_batch wsosd_batch;

wsosd_batch *wsosd_batch_create(void);
void wsosd_batch_destroy(wsosd_batch *b);

/* Додає відеофайл (знаходить поруч відповідні .osd/.srt), а якщо path — папка,
 * то всі відео DVR у ній. out_dir може бути NULL/"" (= поруч із джерелом).
 * Повертає кількість доданих завдань. */
int  wsosd_batch_add(wsosd_batch *b, const char *path, const char *out_dir,
                     const wsosd_settings *s);
void wsosd_batch_remove(wsosd_batch *b, int index);
/* Задає відрізок (секунди відео) для одного завдання; 0 = від початку / до кінця. */
void wsosd_batch_set_range(wsosd_batch *b, int index, double start_s, double end_s);
/* Позначає завдання для обробки (1) або виключає його (0). */
void wsosd_batch_set_checked(wsosd_batch *b, int index, int checked);
/* свої приховані комірки файлу (mask == NULL — повернутися до спільних із налаштувань) */
void wsosd_batch_set_mask(wsosd_batch *b, int index, const uint8_t *mask, int blur);
/* чи сховано в елемента хоч одну комірку */
int wsosd_batch_item_has_mask(const wsosd_batch_item *it);
/* увімкнути / вимкнути свої комірки файлу, не стираючи їх */
void wsosd_batch_set_mask_on(wsosd_batch *b, int index, int on);
/* Нові шляхи файлів завдання (після перейменування на диску). */
/* Повертає завдання в чергу (для повторного рендеру) або ставить йому стан. */
void wsosd_batch_reset(wsosd_batch *b, int index);
void wsosd_batch_set_state(wsosd_batch *b, int index, wsosd_job_state state, const char *message);
void wsosd_batch_set_paths(wsosd_batch *b, int index, const char *video, const char *osd, const char *srt);
/* Перераховує вихідні шляхи для ще не оброблених завдань. */
void wsosd_batch_set_output(wsosd_batch *b, const char *out_dir, const wsosd_settings *s);
void wsosd_batch_clear_finished(wsosd_batch *b);
int  wsosd_batch_count(wsosd_batch *b);
/* Потокобезпечна копія одного завдання. */
int  wsosd_batch_get(wsosd_batch *b, int index, wsosd_batch_item *out);

/* Запускає обробку завдань, що очікують, у `parallel` фонових потоках.
 * Налаштування і шлях до шрифту копіюються. */
int  wsosd_batch_start(wsosd_batch *b, const wsosd_settings *s,
                       const char *font_path, int parallel);
void wsosd_batch_cancel(wsosd_batch *b);
int  wsosd_batch_running(wsosd_batch *b);
/* Чекає, доки завершаться всі робочі потоки. */
void wsosd_batch_wait(wsosd_batch *b);

/* ------------------------------------------------------------------ */
/*  Допоміжне                                                          */
/* ------------------------------------------------------------------ */

void wsosd_log_quiet(int quiet);   /* приглушити повідомлення FFmpeg    */
int64_t wsosd_file_size(const char *path);   /* розмір файлу (шлях UTF-8), -1 якщо немає */

/* Склеює inputs[0..n-1] в один файл out (заставки + основне відео). Розмір і частота
 * кадрів — від inputs[main_idx]; кодер, якість і стиснення — з налаштувань. */
int wsosd_join(const char *const *inputs, int n, int main_idx, const char *out, const wsosd_settings *s,
               wsosd_progress_cb cb, void *user, volatile int *cancel, char *err, size_t errlen);

/* Короткий опис готового відеофайлу: «1920×1080, 60 к/с, H.264, 3:12, 25,10 МБ».
 * params — параметри, з якими wsosd його зробив (з метаданих), або "". 0 = успіх. */
int wsosd_media_summary(const char *path, char *summary, size_t n, char *params, size_t pn);

/* Папка, куди піде результат для файлу ref: out_dir (або папка ref) + підпапка дд.мм.рр,
 * якщо ввімкнено out_by_date. Туди ж зберігаються скріншоти. */
void wsosd_output_dir(const char *ref, const char *out_dir, const wsosd_settings *s, char *dir, size_t n);

/* Розпаковує ZIP (методи store/deflate) у dest, відкидаючи strip перших компонентів шляху. 0 — успіх. */
int wsosd_unzip(const char *zip, const char *dest, int strip, char *err, size_t errlen);
/* Метадані файлу текстом (контейнер, потоки, теги) — для «Метадані…». */
int wsosd_media_info(const char *path, char *out, size_t n);
/* «v1.2.3» -> число для порівняння версій */
long wsosd_version_code(const char *v);

/* Зберігає кадр RGBA у PNG (шлях у UTF-8). 0 — успіх. */
int wsosd_save_png(const char *path, const uint8_t *rgba, int w, int h, char *err, size_t errlen);

/* Мініатюри кадрів для стрічки підрізки: count кадрів висотою th, рівномірно по відео.
 * *rgba_out — count * (*tw_out) * th * 4 байтів (free()). */
int wsosd_thumbs(const char *video, int count, int th, volatile int *cancel, uint8_t **rgba_out, int *tw_out,
                 double *duration, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif

#endif /* WSOSD_H */
