# Сторонні компоненти

UA_OSD (wsosd) використовує такі сторонні компоненти. Їхні ліцензії сумісні з GPL-3.0,
під якою розповсюджується сам проєкт (див. [LICENSE](LICENSE)).

| Компонент | Де в проєкті | Ліцензія | Джерело |
|---|---|---|---|
| stb_image v2.30 (Sean Barrett) | `third_party/stb_image.h` | MIT або Public Domain (на вибір) | https://github.com/nothings/stb |
| NanoSVG (Mikko Mononen) | `third_party/nanosvg.h`, `third_party/nanosvgrast.h` | zlib | https://github.com/memononen/nanosvg |
| Шрифти OSD (Betaflight, INAV, ArduPilot, KISS Ultra, generic) | `fonts/builtin/` | GPL-3.0 | https://github.com/fpv-wtf/msp-osd, коміт `ef9d906cf43ac939799ef04287b19bfbd1bd968f` |
| FFmpeg (libavcodec, libavformat, libavutil, libswscale, libswresample) | не в репозиторії; підключається під час збірки, у пакеті — DLL | GPL-3.0 (збірка BtbN *gpl-shared*, `--enable-gpl --enable-version3`, з x264/x265) | https://ffmpeg.org, https://github.com/BtbN/FFmpeg-Builds |

## Де лежать тексти ліцензій

- У репозиторії: [`LICENSE`](LICENSE) (UA_OSD, GPL-3.0), [`licenses/stb_image-MIT.txt`](licenses/stb_image-MIT.txt),
  [`licenses/nanosvg-zlib.txt`](licenses/nanosvg-zlib.txt), [`packaging/FONTS-LICENSE.txt`](packaging/FONTS-LICENSE.txt).
  Власні файли проєкту позначено `SPDX-License-Identifier: GPL-3.0-or-later`.
- У готовому пакеті: `LICENSE.txt` у корені та папка `app\licenses` (кнопка «Ліцензії…» у вкладці «Програма»):
  `UA_OSD-GPL-3.0.txt`, `FFmpeg-LICENSE.txt`, `FFmpeg-SOURCE.txt` (точна версія FFmpeg, коміт і посилання
  на вихідний код), `stb_image-MIT.txt`, `nanosvg-zlib.txt`, `fonts-msp-osd.txt`, `THIRD_PARTY.txt`.

## Примітки

- **NanoSVG** (zlib): заголовки з копірайтом у файлах `nanosvg*.h` не можна видаляти чи змінювати.
  Парсер NanoSVG базується на прикладі SVG з Anti-Grain Geometry 2.4 (© 2002–2004 Maxim Shemanarev).
- **Шрифти OSD**: дизайн «Unify Europa» від SNEAKY_FPV (https://sites.google.com/view/sneaky-fpv/home),
  розповсюджується в msp-osd з дозволу автора. Деталі — у `fonts/builtin/README.txt`
  та `packaging/FONTS-LICENSE.txt`. Шрифти вбудовуються у виконуваний файл під час збірки.
- **FFmpeg**: збірка GPL, тож увесь пакет поширюється на умовах GPL-3.0. Точна версія й посилання на вихідний
  код — у `app\licenses\FFmpeg-SOURCE.txt` (створюється під час збірки). На запит вихідний код буде надано
  через https://github.com/asavliuk/wsosd/issues.
- Ідея та порівняння в README стосуються проєкту walksnail-osd-tool (https://github.com/avsaase/walksnail-osd-tool);
  код UA_OSD написано окремо на C.
