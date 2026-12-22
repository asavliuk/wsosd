# Сторонні компоненти

UA_OSD (wsosd) використовує такі сторонні компоненти. Їхні ліцензії сумісні з GPL-3.0,
під якою розповсюджується сам проєкт (див. [LICENSE](LICENSE)).

| Компонент | Де в проєкті | Ліцензія | Джерело |
|---|---|---|---|
| stb_image v2.30 (Sean Barrett) | `third_party/stb_image.h` | MIT або Public Domain (на вибір) | https://github.com/nothings/stb |
| NanoSVG (Mikko Mononen) | `third_party/nanosvg.h`, `third_party/nanosvgrast.h` | zlib | https://github.com/memononen/nanosvg |
| Шрифти OSD (Betaflight, INAV, ArduPilot, KISS Ultra, generic) | `fonts/builtin/` | GPL-3.0 | https://github.com/fpv-wtf/msp-osd, коміт `ef9d906cf43ac939799ef04287b19bfbd1bd968f` |
| FFmpeg (libavcodec, libavformat, libavutil, libswscale, libswresample) | не в репозиторії; підключається під час збірки, у пакеті — DLL | GPL (збірка BtbN *gpl-shared* з x264/x265); LGPL — у збірках без GPL-компонентів | https://ffmpeg.org, https://github.com/BtbN/FFmpeg-Builds |

## Примітки

- **NanoSVG** (zlib): заголовки з копірайтом у файлах `nanosvg*.h` не можна видаляти чи змінювати.
  Парсер NanoSVG базується на прикладі SVG з Anti-Grain Geometry 2.4 (© 2002–2004 Maxim Shemanarev).
- **Шрифти OSD**: дизайн «Unify Europa» від SNEAKY_FPV (https://sites.google.com/view/sneaky-fpv/home),
  розповсюджується в msp-osd з дозволу автора. Деталі — у `fonts/builtin/README.txt`
  та `packaging/FONTS-LICENSE.txt`. Шрифти вбудовуються у виконуваний файл під час збірки.
- **FFmpeg**: у готовому пакеті поряд з програмою лежить `FFMPEG-LICENSE.txt`. Вихідний код FFmpeg
  доступний на https://ffmpeg.org та в репозиторії збірок BtbN.
- Ідея та порівняння в README стосуються проєкту walksnail-osd-tool (https://github.com/avsaase/walksnail-osd-tool);
  код UA_OSD написано окремо на C.
