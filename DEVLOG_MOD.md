# DEVLOG_MOD: psp-visual-mod

Хронология модификации GBAdhoc под PSP Street (PSP-E1000, 64 MB RAM, CFW 6.60 PROMOD-C2p).
Хост: Windows 11, сборка строго в Docker (`pspdev/pspdev`), переводы строк LF.

## Шаг 0 — Развёртывание форка, базовая сборка, автотесты, первый push

### Окружение и репозиторий

- Локальный путь: `C:\Users\user\Desktop\Vibecoding\GBAdhoc-PSP\GBAdhoc`
  (клон в подпапку `GBAdhoc`, чтобы не смешивать клон с будущими служебными файлами).
- `origin`: https://github.com/mishakleshev-bit/GBAdhoc.git
- `upstream`: https://github.com/ShoshinFauteux/GBAdhoc.git
- Рабочая ветка: `psp-visual-mod` от `origin/main`.
- Базовый коммит: `744c1de` (`744c1de6cabf7730d80f87447956bca67a61f35e`) —
  "README: credit the 5.1.0 trailer music (Feather, Nujabes)".
- Инструменты: git 2.54.0.windows.1, Docker 29.10.1 (linux).
- WSL на хосте не установлен (`wsl --status`: WSL not installed), нативного gcc нет.
- `python3` в Git Bash указывал на заглушку Microsoft Store, поэтому в `PATH`
  подставлена обёртка `python3 -> python` (Python 3.14.4); в скриптах репозитория
  она нужна для `layout_lock.py`, `abi_asserts.py` и разбора PBP.

### .gitattributes и переводы строк

- Корневой `.gitattributes` создан: `* text=auto eol=lf`
  (в `gpsp/.gitattributes` уже есть более специфичные правила, они имеют приоритет).
- Проверка `gpsp/tools/build.sh`: 774 LF, 0 CRLF; один одиночный CR (байт 24679)
  является намеренным литералом внутри `tr -d '...'` в shell-коде, а не переводом строки.
  Файл не изменялся.
- Проверка `gpsp/build.sh`: 102 LF, 0 CR, 0 CRLF.

### Базовая сборка release

Первый запуск с плавающим тегом `pspdev/pspdev:latest` (на момент шага —
digest `sha256:197b0f4e483ad9d1a24cf43a1656d2bd19ab372666421d181c37d2b5fbb0b945`,
создан 2026-12-03) упал на линковке:

```
layout pin ro: the code before it grew past the pinned address, which would spend
a PSP-1000 heap page; tools/layout/layout_lock.py regen decides
```

Это несовпадение тулчейна с зафиксированным `tools/layout/layout.lock`. В репозитории
тулчейн закреплён по digest (`gpsp/tools/build_perf.py`,
`gpsp/releases/candidate-2026-09-15/manifest.json`):

```
pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0
```

С закреплённым digest чистый release собирается и проходит layout lock.

Воспроизводимая команда (Git Bash; из PowerShell — через `bash.exe -lc "..."`):

```bash
cd /c/Users/user/Desktop/Vibecoding/GBAdhoc-PSP/GBAdhoc
DOCKER_IMAGE='pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0' \
  gpsp/tools/build.sh release
```

Опционально `--out DIR` складывает манифест и копии артефактов в `DIR`.

Результат сборки (`gpsp/psp/build-manifest.json`, 2026-12-16T14:13:52Z):

| Параметр | Значение |
|---|---|
| `profile` / `title` | `release` / `GBAdhoc` |
| `sourceCommit` / `sourceTree` | `744c1de6cabf7730d80f87447956bca67a61f35e` / `a72c7306d3cf6e6cfb4caef867414266919aa882` |
| `linkStamp` | `5ec636d` (из `LINK_STAMP`, он же `GPSP_VERSION`) |
| `cleanRebuild` | `true` |
| `workingTreeClean` | `false` (на момент сборки `.gitattributes` и `DEVLOG_MOD.md` ещё не были закоммичены) |
| `dockerImage` | `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0` |
| `layoutLock` | `release:ok` (layout.lock `[release]`: 77 записей, 0 отличий) |
| segments | 4 program headers, 3 PT_LOAD |
| image bytes | 12949900 |
| boot heap PSP-1000 / PSP Go | 11146652 / 39458204 B (floor 4194304) |
| `gpsp_adhoc.elf` md5 | `703a632f326cb569de15417d76d82325` |
| `EBOOT.PBP` md5 | `9e2bc3c8e49d7445256785ec3e0e60f7` |

Артефакты:

| Артефакт | Путь | Размер, байт | SHA256 |
|---|---|---:|---|
| EBOOT.PBP | `gpsp/psp/EBOOT.PBP` | 3391485 | `9d74754e1e4b5a124040b8119f78fc7b3c5e6c3eb13086bfc44275c8db68a2b7` |
| gbadhoc_me.prx | `gpsp/psp/me/gbadhoc_me.prx` | 159694 | `2c85da4c8088c3d4b81e463f9c996b0f35aafd3d16ffd1e587e5fd940775679e` |
| gpsp_adhoc.elf | `gpsp/psp/gpsp_adhoc.elf` | 7541952 | md5 `703a632f326cb569de15417d76d82325` |

Примечание: `psp/home/gbadhoc_home.prx` (4166 B) и online/rooms/usb PRX —
штатные `EXTRA_TARGETS` того же make, манифест хранит их SHA256.

### Как собирается `gbadhoc_me.prx`

`gpsp/psp/Makefile` перечисляет `EXTRA_TARGETS = EBOOT.PBP me/gbadhoc_me.prx
home/gbadhoc_home.prx $(ONLINE_PRX)`, поэтому `make` в `/build/psp` внутри
`gpsp/tools/build.sh release` автоматически запускает под-make `me`:

```
make -C me PSP_PIXFMT=psp5650 ME_CATCH=1 ...
psp-prxgen gbadhoc_me.elf gbadhoc_me.prx
```

(подтверждено `gpsp/.build-eboot.log`, строки 99-115; файл PRX новее EBOOT.PBP).
`psp-fixup-imports` для EBOOT и PRX отработал без предупреждений
(`stubs out of order` / `could not fixup` — 0 вхождений).

Отдельная воспроизводимая команда только для ME PRX (проверена на отдельном
detached worktree `HEAD`; результат побайтово совпал с артефактом release):

```bash
docker run --rm -v "<repo>:/build" -w /build/gpsp/psp/me \
  pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0 \
  sh -c "make PSP_PIXFMT=psp5650 ME_CATCH=1"
```

Получено: 159694 B, SHA256 `2c85da4c8088c3d4b81e463f9c996b0f35aafd3d16ffd1e587e5fd940775679e`.

### Host-автотесты видео/дисплея

Набор `video_buffers` в `gpsp/tools/run_host_tests.py` (компилирует 6 бинарников):
`test_video_buffers.c`, `test_video_capture.c`, `test_video_geometry.c` (обычный и
`-DUSE_PSP_RGB565_FORMAT`, внутри sharp bilinear), `test_color_rows.c` (оба порядка
пикселей), `test_display_profiles.c` (внутри sharp bilinear).

`python gpsp/tools/run_host_tests.py --only video_buffers` на хосте дал
`SKIP video_buffers: no C compiler ... WSL is unavailable` и закэшировал
PSP SDK-заголовки из образа в `gpsp/.sdk-include/sdk` (каталог в `.gitignore`).
Те же команды из набора выполнены в Docker `gcc:13` (gcc 13.5.0), репозиторий
смонтирован в `/build`, рабочий каталог `/build/gpsp`, SDK `-I.sdk-include/sdk`:

```bash
docker run --rm -v "C:\Users\user\Desktop\Vibecoding\GBAdhoc-PSP\GBAdhoc:/build" \
  -v "C:\Users\user\AppData\Local\Temp\opencode:/work:ro" \
  -w /build/gpsp gcc:13 sh /work/run_video_suite.sh
```

Результаты (все PASS, 0 FAIL):

| Тест | Результат |
|---|---|
| `test_video_buffers.c` | `PASS: 64,000 swap schedules, skipped frames, aliases and API errors` |
| `test_video_capture.c` | `test_video_capture: ok` |
| `test_video_geometry.c` (default) | 9/9 PASS, включая `PASS sharp: 2x2 prescale for GBA fit/stretch, 2x2/3x2 for GB, nearest at 1x and 2x, VRAM layout` и `PASS sharp presets: TRIANGLE keeps the chosen smoothing` |
| `test_video_geometry.c` (`USE_PSP_RGB565_FORMAT`) | 9/9 PASS, те же проверки sharp |
| `test_color_rows.c` | `PASS colour rows: native exact, GBA = gba_cc_lut for all 32768, B&W neutral/monotonic, blended pixels` (native и RGB565) |
| `test_display_profiles.c` | 8/8 PASS, включая `PASS sharp bilinear: third filter value, per console, INI-compatible` |

### Коммит и push

- В коммит включены только `.gitattributes` и `DEVLOG_MOD.md`; исходный код
  эмулятора не изменялся.
- Ветка `psp-visual-mod` запушена в `origin`.

## Шаг 1 — Scale2x (EPX) на Media Engine + libgu downscale

### Идея

`Scale2x (EPX)` удваивает картинку по правилам «диагональ достраивается,
плоская область не трогается», поэтому края остаются краями без размытия
линейного фильтра. 2x-картинка (480x320 для GBA) рисуется на экран как
текстура: `GU_NEAREST` в режиме 2x (кадр 1:1, средние 272 строки из 320),
`GU_LINEAR` в Fit/Stretch (это downscale, и EPX-края в нём не «плывут»).
Работает и на Media Engine (ME рисует 2x рядом с обычным 1x-кадром), и на
CPU (дублирование в sharp-target в VRAM).

### Файлы

- `gpsp/psp/scale2x.h` (новый) — общее ядро EPX: `static inline
  scale2x_rgb565(src, src_w, src_h, src_pitch, dst, dst_pitch)` без
  PSP-зависимостей (годится и для ME на C++, и для `video_psp.c`, и для
  хост-теста). Пары пикселей — одним 32-битным словом (`sw` на MIPS);
  в конце каждой строки дублируется столбец `2*w`, после последней
  строки — строка `2*h` вместе с краем, чтобы билинейный тап за краем
  читал край картинки, а не мусор.
- `gpsp/psp/me/me_mbox.h` — в конец `me_render_desc` добавлены
  `scale2x_magic/en/out/pitch` (`ME_SCALE2X_MAGIC 0x53325831 "S2X1"`,
  `ME_SCALE2X_W/H/PITCH`); `ME_MBOX_VERSION` не менялся, дескриптор 68 B
  (было 52) при лимите 128.
- `gpsp/psp/me/me_render_glue.cc` — после штатной 1x-записи в `d->out`
  (не тронута: Rewind, скриншоты, glow и checksum работают как раньше)
  вызывается `scale2x_rgb565(me_out, 240, 160, GBA_SCREEN_PITCH, ...)` при
  валидных magic/en/out/pitch; `static_assert(sizeof(me_render_desc) <= 128)`.
- `gpsp/psp/fe/merend.{a,b,c,d}.inc.c` (через cutlist/replay) — два
  2x-буфера `512 x 321 x 2` (по 328 704 B, 64B-aligned) и
  `g_mer_stage_2x_valid[2]`; выделяются последними из volatile pool под
  границей движка, при init обнуляются и сбрасываются из D-cache, при
  teardown/suspend/resume/drop инвалидируются. `me_rend_fill_desc()` пишет
  поля `scale2x_*` и валидность стадии, `me_rend_present()` рисует 2x,
  когда стадия валидна и режим активен, иначе 1x. Во время записи rewind
  движок рисует прямо в окна rewind, поэтому 2x делается и для таких
  кадров (иначе Scale2x был бы выключен при включённом Rewind); экраны
  показа/переигровки rewind остаются 1x.
- `gpsp/psp/fe/display.c.inc.c` — `me_rend_redraw()` (превью цвета)
  явно гасит `scale2x_*` и сбрасывает валидность записываемой стадии.
- `gpsp/psp/fe/rewind.inc.c` — при переуказании стадии на окно rewind
  (`psp_rewind_show_end`) её 2x-валидность сбрасывается.
- `gpsp/psp/video_psp.h/.c` — `VID_SMOOTH_SCALE2X = 3`,
  `VID_SMOOTH_MODES = 4`, имя `scale2x`; `vid_filter_join(3, 0) =
  VID_FILTER_BILINEAR` (старая сборка читает bilinear, не LCD grid),
  `vid_filter_split()` никогда не выдаёт 3 в smooth; новая
  `vid_draw_prestaged_2x()` (512-pitch текстура, полосы по 64 тексела,
  источник `u=0..2w`, `v=2*sy0..2*(sy0+sh)`, `grid_draw` поверх, glow из
  1x-буфера); CPU-fallback в `vid_draw_frame()` через sharp-target.
- `gpsp/psp/ui_psp.c` — значение `scale2x` и подсказка
  «Scale2x: smooths edges without blurring.»; строка Smoothing
  по-прежнему недоступна в режиме 2x.
- `gpsp/tools/test_scale2x.c` (новый), `test_video_geometry.c`,
  `test_display_profiles.c`, `test_lowlat_policy.c`, `test_ff_pipeline.c`,
  `tests/test_psp_runtime.py`, `tests/test_sleep_holds.py`,
  `run_host_tests.py` — тесты и их заглушки.
- `gpsp/tools/refactor/cutlist.txt`, `gpsp/psp/fe/README.md` —
  регенерированы; `gpsp/docs/REWIND.md` §10.5 — новые числа пула.

### CONFIG.INI

`smooth_gba/gb/gbc = 3` пишется рядом с legacy `filter_*`; новый build
читает старый файл как раньше (0..5 через split), старая сборка читает
`smooth=3` как bilinear (join), а `filter=3` из старого файла остаётся LCD
grid'ом. `vid_cycle_preset()` (Triangle) получает имена `fit scale2x` /
`stretch scale2x` и не ломает пять прежних пресетов.

### Память volatile pool

`PSP_VM_ENGINE_BYTES` поднят с 1 MiB до 1.5 MiB (`24 * 64 KiB`). Худший
случай карва движка теперь 1 539 840 B: desc 128 + 2 захвата 46 208 +
2 стадии 164 864 + 2 2x-стадии 657 408 + work area 278 016 + midframe log
294 912 + shadow 98 304. 2x-стадии выкариваются последними: если места
меньше, они не выделяются (`g_mer_stage_2x[i] = NULL`) и фронтенд рисует
1x. Rewind теперь получает 2.5 MiB пула вместо 3 MiB; при 2 MiB истории
недостающее уходит в heap, как и раньше для больших колец; пересечения нет
(`psp_rewind_pool_check`).

### Сборка и layout

- Release-сборка закреплённым `pspdev` digest; layout.lock: две страницы
  PSP-1000 heap — pin `fe_common` (+8 KiB всем последующим) и pin `ro`
  (+8 KiB), затем два проверяемых анкера (`pace_frame`, `netpacket_iface`)
  перезаписаны штатной `layout_lock.py write release` (аппаратный A/B
  перемещения в этой задаче не проводился).
- `psp-fixup-imports`: без предупреждений для EBOOT и ME PRX.

### Результаты

| Что | Значение |
|---|---|
| Хост-тесты `video_buffers` (вкл. новый `test_scale2x`) | все PASS, 0 FAIL |
| Frontend-тесты (`test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce`, `test_lowlat_policy`, `run_ff_tests`) | все PASS |
| `EBOOT.PBP` | 3 407 869 B, SHA256 `27c9c3cc7a40905c1d8dcad3b1aa4c4ab0c76e94f2c089229a05ba765b4cf782` |
| `gbadhoc_me.prx` | 160 238 B, SHA256 `9d8f3a6085c6222b742e77f1ea41203a696e034b68a0662cd8fab385c7a4892d` |
| `gpsp_adhoc.elf` | 7 565 960 B, md5 `4a4203a819dcfb27cc321a38151c49c2` |
| `layout.lock` | `release:ok` (77 записей, 0 отличий) |
| PSP-1000 boot heap | 11 130 268 B (было 11 146 652; −16 384 = две страницы) |
| `psp-fixup-imports` | чисто (EBOOT и ME PRX) |

## Шаг 1.1 — scale2x sharp, crisp 2x и шорткат Smoothing

### Новые ядра (`gpsp/psp/scale2x.h`)

- `scale2x_rgb565` не тронута.
- `scale2x_sharp_rgb565` — EPX с защитой прямых углов 90°. Для пикселя E и
  окна 3x3 (`A B C / D E F / G H I`, с клампингом) при `B != H && D != F`:
  `E0 = (D == B && !(A == B && C == B && G == D)) ? D : E` и так же для
  E1/E2/E3. Выпуклый и вогнутый углы рамки, блока и буквы остаются
  квадратными, настоящие 45° диагонали (залитые и 1-px) сглаживаются.
- `crisp2x_rgb565` — каждый пиксель становится ровным квадратом 2x2 (0 %
  скругления углов), цвет `E + (lap >> 4)`, где `lap = 4*E - B - D - F - H`
  по каждому 5/6/5-полю отдельно, с клампом в диапазон поля. Арифметический
  сдвиг: без деления, переполнение канала невозможно.
- Обе пишут пары 32-битными словами и дублируют +1 столбец/строку, как
  `scale2x_rgb565`.

### ME-протокол

- `me_render_desc` по размеру не менялся (68 B), `ME_MBOX_VERSION` не
  менялся. `scale2x_en` теперь код режима: `ME_SCALE2X_OFF/EPX/SHARP/CRISP`
  (0..3); старый модуль читает 2/3 как «включено» и рисует EPX (плавная
  деградация).
- `me_render_glue.cc` диспатчит код на три ядра.

### Хост ME и видеослой

- `g_mer_stage_2x_valid[]` хранит КОД ядра (0..3), а не флаг: смена режима
  между post и present даёт 1x на один кадр, а не чужую картинку.
- `mer_2x_mode()` называет ядро по текущему look; `me_rend_fill_desc`
  передаёт его в desc, `me_rend_present` рисует 2x только при совпадении.
- `VID_SMOOTH_SCALE2X_SHARP = 4`, `VID_SMOOTH_CRISP2X = 5`,
  `VID_SMOOTH_MODES = 6`, `vid_smooth_uses_2x()`; имена `scale2x sharp` и
  `crisp 2x`; join → bilinear, split не выдаёт 3..5; Triangle называет
  пресеты `fit scale2x sharp` / `stretch crisp 2x` и т.п.
- CPU fallback `vid_draw_frame` прогоняет нужное ядро в sharp-target.

### Шорткат Smoothing

- `CTL_SC_SMOOTH` добавлен последним шорткатом (перед `CTL_SC_END`),
  ключ `bind_smooth`, по умолчанию не назначен; бит `CTL_FIRE_SMOOTH`.
- В игровом цикле шорткат циклит только `g_pcfg.smooth` (Scale не
  меняется), применяет через `pcfg_display_set_rows` + `psp_display_apply`,
  сохраняет профиль и показывает toast `Smoothing: <имя>`.
- Строка Smoothing есть в Settings → Controls (`CTL_ROWS`), биндится как
  любой шорткат.

### Результаты

| Что | Значение |
|---|---|
| Хост-тесты `video_buffers` (вкл. `test_scale2x` с тремя ядрами) | все PASS |
| `ctl_map` (4 варианта таблицы) | PASS |
| `test_ctl_chips`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 407 869 B, SHA256 `dc430fa4857ef822b0f7959d86a2d6a0fd6272bc63333afb0ce1f2f8b9d9f853` |
| `gbadhoc_me.prx` | 161 470 B, SHA256 `845c24c636bf86f7b3cf0021598ce5c96ba7c7439988312c6780f5d32f0e5cf2` |
| `gpsp_adhoc.elf` | 7 576 716 B, md5 `4c733b28fe50d599ef1eb08cc7a67221` |
| `layout.lock` | `release:ok`; новых страниц нет, три анкера перезаписаны `write` (`size frame_loop` 22276→22380, `pace_frame` 0x03c8→0x03e8, `netpacket_iface` 0x1f28→0x1f38); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 130 268 B (как в Шаге 1) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.2 — scale2x sharp, crisp 2x, reverse-AA 2x, DDT 2x и шорткат Smoothing

### Ядра (`gpsp/psp/scale2x.h`)

- Классический EPX (`scale2x_rgb565`) удалён. Теперь четыре ядра:
  `scale2x_sharp_rgb565` (EPX с защитой прямых углов 90°),
  `crisp2x_rgb565` (ровный квадрат 2x2 + деликатный unsharp mask),
  `reverse_aa2x_rgb565` (направленный AA по кресту 5x5) и
  `ddt2x_rgb565` (distance-directed interpolation по ячейке 2x2).
- Общий контракт: проверки аргументов, последовательная запись в некэшируемую
  RAM ME (верхняя строка пары идёт прямо в `dst`, нижняя копится в
  L1-кэшированном `row1[256]` и сливается одним проходом; при `src_w > 256`
  простой фолбэк с чередованием), затем `+1` столбец и `+1` нижняя строка из
  `row1`, а не обратным чтением некэшируемой памяти.
- Fast-path'ы: crisp — плоское окружение не распаковывает каналы;
  reverse-AA — при отсутствии вертикального и горизонтального края (или
  центре 0/max) внешнее кольцо 5x5 не читается; DDT — равные углы ячейки
  дают ровный блок. Все они побитово эквивалентны полным формулам (эталоны
  в тесте).
- `SCALE2X_ATTR`: в `video_psp.c` ядра и `scale2x_pick()` уходят в
  `.text.fe_cold2` (`noinline`, `Os`) после всех пинов; на Media Engine
  атрибут пуст, `psp-g++ -O2` решает сам (он не инлайнит ядра в
  `me_render_run`, кадр стека `me_render_run` остался 64 B).

### ME-протокол

- `me_render_desc` не менялся (68 B), `ME_MBOX_VERSION` не менялся.
  `scale2x_en` — код ядра: `ME_SCALE2X_OFF/SHARP/CRISP/RAA/DDT` (0..4);
  старый модуль читает любое ненулевое значение как «рисовать 2x».
- `me_render_glue.cc` диспатчит код на четыре ядра.

### Видеослой и настройки

- `VID_SMOOTH_SCALE2X_SHARP = 3`, `VID_SMOOTH_CRISP2X = 4`,
  `VID_SMOOTH_REVERSE_AA = 5`, `VID_SMOOTH_DDT2X = 6`,
  `VID_SMOOTH_MODES = 7`, `VID_SMOOTH_ALT_CYCLE (-1)`;
  `vid_smooth_uses_2x()` = 3..6. `join` отдаёт bilinear (или grid), split
  никогда не выдаёт 2x-режимы. Имена: `scale2x sharp`, `crisp 2x`,
  `reverse-aa 2x`, `ddt 2x`; Triangle называет пресеты ими же.
- CPU-фолбэк `vid_draw_frame` прогоняет нужное ядро в sharp-target.
- `smooth_alt` в `psp_config` (CONFIG.INI `smooth_alt`, -1 = цикл всех,
  иначе конкретный режим), строка Display → «Smoothing hotkey» сразу после
  Smoothing с подсказкой про A/B/цикл.

### Шорткат Smoothing (A/B)

- `CTL_SC_SMOOTH` (`bind_smooth`, по умолчанию не назначен),
  `CTL_FIRE_SMOOTH`; строка есть в Settings → Controls.
- `smooth_alt < 0`: цикл `g_pcfg.smooth` через `pcfg_display_set_rows` +
  `psp_display_apply` + `pcfg_display_save`, Scale не трогается.
- `smooth_alt >= 0`: `g_smooth_alt_on` инвертируется, `vid_set_look(scale,
  target, effect)` показывает A (сохранённый look) или B (выбранный режим)
  без записи `g_pcfg.smooth` и профиля; любой `psp_display_apply`
  сбрасывает флаг в A.
- Тосты: `osd_toast_drop()` перед каждым `osd_toast(...)`, чтобы текст
  менялся мгновенно: `Smoothing: <имя>` или `Smoothing [A]/[B]: <имя>`.

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (4 ядра против наивных эталонов, 1x1/2x2/3x3/240x160/260x4, +1 края, канарейки, ASan/UBSan) | PASS |
| `video_buffers` (весь набор) | PASS |
| `ctl_map` (4 варианта таблицы) | PASS |
| `test_ctl_chips`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `1d26225b6961d2e3387c19029543692469fa2a7f70da335bbf2eeceab4e4b91f` |
| `gbadhoc_me.prx` | 166 134 B, SHA256 `399bacc97c3ed7f76226b7e26b2a9089ca0d98fed44810881eafb805dca59df2` |
| `gpsp_adhoc.elf` | 7 594 336 B, md5 `1eca34bf52d57816b2922be4cdfccebf` |
| `layout.lock` | `release:ok`, без `--spend-page`; три анкера перезаписаны `write` (`size frame_loop` 22380→22556, `pace_frame` 0x03e8→0x03f8, `netpacket_iface` 0x1f38→0x1f58); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B (было 11 130 268; −8 192 — рост образа, не страница пина) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.3 — три 2x-ядра, кэшируемая запись 2x на Media Engine, ранний выход reverse-AA

### Удаление ddt 2x

- `ddt2x_rgb565`, `ddt_diff`, `ddt_ch` удалены из `scale2x.h`;
  `ME_SCALE2X_DDT` — из `me_mbox.h` и `me_render_glue.cc`;
  `VID_SMOOTH_DDT2X` — из `video_psp.h` (`VID_SMOOTH_MODES = 6`).
- Обновлены `merend.d.inc.c` (`mer_2x_mode`), `video_psp.c` (`vid_smooth_name`,
  `scale2x_pick`), `ui_psp.c` (`set_info`) и тесты (`test_scale2x.c`,
  `test_video_geometry.c`, `test_display_profiles.c`).
- Остались три быстрых ядра: `scale2x sharp`, `crisp 2x`, `reverse-aa 2x`.

### Кэшируемая запись 2x-буфера на Media Engine

- `me_render_glue.cc` определяет `SCALE2X_ME_CACHE` только под `__mips__`,
  проверяет `!(scale2x_out & 63)` и `!(scale2x_pitch & 31)`, передаёт ядрам
  КЭШИРУЕМЫЙ указатель (`scale2x_out & ~0x40000000`) и после ядра выполняет
  `sync` (под `#ifdef __mips__`) до публикации результата в mailbox.
- `scale2x.h`: при `SCALE2X_ME_CACHE` каждая выходная строка захватывается
  `cache 0x18` (Create Dirty Exclusive) по 64-байтовым линиям, пишется
  напрямую в кэш (без `row1[256]`) и сразу после строки сбрасывается
  `cache 0x1b` (Hit Writeback Invalidate); для последней строки сначала
  копируется `r1` в `edge` (с захватом), затем сбрасываются `r0`, `r1` и
  `edge`. В `video_psp.c` и хост-тестах макрос не определён — прежняя
  логика с `row1`.
- `psp-objdump` по `gbadhoc_me.prx` подтверждает циклы `cache 0x18` /
  `cache 0x1b` и `sync`.

### reverse-AA

- В `raa_ch()` при `t16 == 0 && s16 == 0` все четыре субпикселя сразу равны
  `ev` (без 4× сдвига и клампа): побитово эквивалентно полной формуле, что и
  проверяет независимый эталон в `test_scale2x.c`.

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (3 ядра против наивных эталонов, 1x1/2x2/3x3/240x160/260x4, +1 края, канарейки, ASan/UBSan) | PASS |
| `video_buffers` (весь набор) | PASS |
| `ctl_map` (4 варианта таблицы) | PASS |
| `test_ctl_chips`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `58d8269d86e7533c44dfeae322f1a250f47853ac8f8192387be356853fb8eeda` |
| `gbadhoc_me.prx` | 164 038 B, SHA256 `3aa60e0098af311ea0787e5cc6c7b3115971b2bf95d2e610cb6257f4f2b997a3` |
| `gpsp_adhoc.elf` | 7 588 484 B, md5 `e46b2018bc6204903dbf577ab89c87c9` |
| `layout.lock` | `release:ok`, без `--spend-page`; три анкера перезаписаны `write` (`size frame_loop` 22556→22552, `pace_frame` 0x03f8→0x03c0, `netpacket_iface` 0x1f58→0x1f40); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B (как в Шаге 1.2) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.4 — пофазный профайлинг Media Engine в OSD

### Что сделано

- `me_mbox.h`: в конец `me_render_desc` добавлены `prof_snap_us`,
  `prof_ppu_us`, `prof_out_us`, `prof_2x_us` (дескриптор 84 B при лимите
  128; `ME_MBOX_VERSION` не менялся).
- `me_render_glue.cc`: фазы одного рендера измеряются 32-битным счётчиком
  `0xBC600000` (1 МГц, kseg1 — без кэш-обслуживания): снимок
  VRAM/OAM/palette до `input_seq`, `me_replay_lines`, 1x write-out и
  2x-проход (0, если выключен). Значения пишутся в конец рендера через
  НЕКЭШИРУЕМЫЙ алиас дескриптора: кэшированная линия модуля остаётся
  чистой и не затирает их поздним writeback'ом; `sync` после 2x-ядра
  остался. На десктопном двойнике (`!__mips__`) счётчик читается как 0.
- Frontend (`merend.b/c/d`, `loop.inc.c`): при ретире рендера
  (`me_rend_retire_if_idle`, `me_rend_frame`) значения складываются в окно
  1 с и читаются тоже через некэшируемый алиас (этот CPU последним писал
  дескриптор кэшированно, его копия линии устарела). Раз в секунду
  считается среднее и текст `  ME snap/ppu/out/2x ms` (одна десятая мс),
  который дописывается к строке FPS-чипа (`osd_chip_fps` → `chip_fps_txt`).
  Teardown очищает окно и текст.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (весь набор, `test_scale2x` внутри) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce` | PASS |
| `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `ddf1679445e322cc6f228314ad5d23f65c7a89be42d2ca6d5be165798635c90b` |
| `gbadhoc_me.prx` | 164 054 B, SHA256 `4621c1bb46ae92b6bf91a70862063730ab58987a86ba5d3007f2b5be5127208d` |
| `gpsp_adhoc.elf` | 7 589 628 B, md5 `a49663ff312dc723339e68cc9e845258` |
| `layout.lock` | `release:ok`, без `--spend-page`; `size frame_loop` 22552→22592 и `pace_frame` 0x03c0→0x062c перезаписаны `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B (без изменений) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.4b — счётчик ME: Allegrex COP0 Count вместо `0xBC600000`

- На реальной PSP Street чтение `0xBC600000` с Media Engine возвращает 0,
  поэтому `me_clock()` в `me_render_glue.cc` читает встроенный счётчик тактов
  Allegrex COP0 `$9` (`mfc0 %0, $9`). Поля `prof_*` несут СЫРЫЕ такты ME
  (за кадр ~5–15 млн, за секунду ≤ 333 млн — в unsigned int помещается с
  запасом).
- `mer_prof_take()` переводит средние такты за кадр в микросекунды делением
  на текущую частоту CPU (`scePowerGetCpuClockFrequency()`, 333 при 0) и
  только потом форматирует миллисекунды с одной десятой; частота читается
  на каждое окно, потому что её можно сменить в Settings.
- Комментарии `me_mbox.h` и `merend.b` обновлены: поля — такты, не
  микросекунды.
- `psp-objdump` по ME PRX подтверждает `mfc0 $9` на границах фаз.

Итог сборки: `layout.lock release:ok` (только `pace_frame` перезаписан
`write`), PSP-1000 boot heap 11 122 076 B, `psp-fixup-imports` чисто,
0 предупреждений; `EBOOT.PBP` 3 416 061 B SHA256
`22e0dbed2f80c452e69095d308419692ae3b52d1125557b469a156851bd3d2e0`,
`gbadhoc_me.prx` 164 294 B SHA256
`7b61d5da2696078b369efef701cf0df454f5de6497963d737aa7ca76c4cdb7fa`.

## Шаг 1.5 — снят профайлер ME, кэшируемая 1x-запись, reverse-AA снова некэшируемый

- Удалён диагностический профайлер Шагов 1.4/1.4b: 4 поля `prof_*` из
  `me_render_desc` (снова 68 B), `me_clock` и замеры фаз в
  `me_render_glue.cc`, `mer_prof` / `mer_prof_take()` / `mer_prof_text()` и
  дописывание `ME ... ms` в FPS-чип, заглушки в тестах. На PSP Street COP0
  `$9` и `0xBC600000` на ME не тикают.
- 1x-запись `d->out` на ME идёт через кэш: при `out`, выровненном на 64 B, и
  `out_pitch`, кратном 32 px, каждая 480-байтовая строка сначала захватывает
  7 полных 64-байтных линий (`cache 0x18`), копируется, затем сбрасываются
  все 8 линий (`cache 0x1b`); 8-я линия не захватывается, чтобы не потерять
  32 байта padding'а 480..511. После цикла — `sync`. Невыровненный путь и
  сборки без `__mips__` остаются некэшируемыми.
- `reverse_aa2x_rgb565` больше не использует `SCALE2X_ME_CACHE`: крест 5x5
  хочет держать 5 входных строк в 16 KiB D-cache ME, поэтому ядро всегда
  пишет через некэшируемый `row1[256]` (ранний выход в `raa_ch` сохранён).
  `scale2x_sharp_rgb565` и `crisp2x_rgb565` остаются кэшируемыми; в glue
  RAA получает некэшируемый указатель, sharp/crisp — кэшируемый.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce` | PASS |
| `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `58d8269d86e7533c44dfeae322f1a250f47853ac8f8192387be356853fb8eeda` — побайтово как в Шаге 1.3: суммарный эффект правок главного ELF нулевой (профайлер добавлен и снят, RAA в CPU-пути препроцессится одинаково); реальные изменения шага живут в ME PRX |
| `gbadhoc_me.prx` | 164 374 B, SHA256 `7c16fa2e9c0e3b04e336def43b64d0579d8e6432a67e45d277d79b7c3a65778c` |
| `gpsp_adhoc.elf` | 7 588 476 B, md5 `8b5b638f033dba8d12f0550ada1cdbbd` |
| `layout.lock` | `release:ok`, без `--spend-page`; `size frame_loop` и `pace_frame` перезаписаны `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B (без изменений) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.6 — пофазный профайлер ME по часам основного CPU и me_prof.csv

- `me_mbox.h`: в конец `me_mbox` добавлен `prof_phase` (`(seq << 4) | phase`,
  1..5), ME пишет его НЕКЭШИРУЕМО; паддинг до 128 B держит вторую кэш-линию
  ящика только за ним. `ME_MBOX_VERSION = 3` и `me_render_desc` (68 B) не
  менялись. ME-таймеров нет (`0xBC600000` / `mfc0 $9` не используются).
- `me_render_glue.cc`: маркеры на границах фаз (1 старт снимка, 2 конец
  снимка перед `me_replay_lines`, 3 конец реплея, 4 конец 1x-записи, 5 конец
  2x/sync).
- `me_host.h/.c`: `me_host_prof_phase()` и `me_host_cmd_seq()` (0, если ME
  выключен).
- Frontend: раз в 2 с (и только при включённом FPS-чипе) после успешного
  post основной CPU опрашивает маркеры (жёсткий таймаут 100 мс, чтобы
  никогда не зависнуть) и меряет snap/ppu/out/2x через
  `sceKernelGetSystemTimeLow()`; строка `  ME s/p/o/x ms` дописывается в
  FPS-чип, последний drawn fps сохраняется для лога.
- Записи копятся в кольце на 64; при teardown (не в игре) холодная
  `mer_prof_flush_csv()` (`.text.fe_cold2`) дописывает их в
  `<base_dir>/me_prof.csv` с заголовком
  `mode,drawn_fps,snap_us,ppu_us,out_us,x2_us,total_us`.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce` | PASS |
| `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `c03d42671da293f86b800df8f649fe217956ac524fb24adb5268ae84370ee47c` |
| `gbadhoc_me.prx` | 164 518 B, SHA256 `837053780ff71e1c76bfe68a4f29ea104ab9c37a9035c1077901bfdd5aa4f922` |
| `gpsp_adhoc.elf` | 7 592 636 B, md5 `5356dc34628d92430286ac6c95721b6d` |
| `layout.lock` | `release:ok`, без `--spend-page`; `size frame_loop` и `pace_frame` перезаписаны `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 113 884 B (было 11 122 076; −8 192 — рост образа, не страница пина) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.7 — бит-точная оптимизация трёх 2x-ядер под Allegrex

Профайлер Шага 1.6 (`prof_phase`, `me_prof.csv`) не тронут: им и сравнить
«было/стало» на PSP Street.

- `S2X_HOT_INLINE`: на ME (`SCALE2X_ME_CACHE`) — `always_inline`, иначе
  `SCALE2X_ATTR static inline`; `s2x_abs`/`s2x_clamp` безветвевые
  (Allegrex `max`/`min`).
- `scale2x sharp`: края строки (`x = 0`, `x = src_w - 1`) вынесены из
  середины (клампинг только там), `D E F` скользят, быстрый путь на
  плоских/прямых участках (`b == h || d == f` -> `ee`), а внутри
  диагональной ветки пары равенств взаимоисключающие — диагонали
  загружаются только в сработавшей ветке, при отсутствии пар не читаются
  вовсе.
- `crisp 2x`: три вызова `crisp2x_ch` заменены одной SWAR-формулой
  (5-битные поля суммируются без переносов, 6-битное сдвигается на месте),
  быстрый выход на плоском кресте, `s_last` — один раз на строку.
- `reverse-aa 2x`: строки `rb1`/`rh1` вынесены из цикла по `x`, `raa_ch`
  всегда инлайнится и возвращает пару 64-битным значением (без массива
  `o[4]` на стеке), добавлен ранний пропуск канала (нулевое расстояние до
  соседа или центр 0/max), и включён `SCALE2X_ME_CACHE` — 2x-буфер
  пишется кэшируемо (`cache 0x18/0x1b`), как у sharp и crisp.
- `me_render_glue.cc`: все три ядра получают кэшируемый 2x-буфер; `sync`
  перед публикацией результата сохранён.

### Проверка

- `test_scale2x` (host): все три ядра против независимых наивных эталонов
  (формулы коммита `b06a11b`) на случайных кадрах, размерах 1x1..9x9,
  фиксированных 1x1/2x2/3x3/240x160/260x4, с `+1` краями, канарейками и
  ASan/UBSan: PASS.
- `video_buffers` (весь набор): PASS.
- `psp-objdump` по ME PRX: 0 вызовов `jal raa_ch` / `jal crisp2x_px` (всё
  инлайнится), 127 инструкций `min`/`max`, кадр `me_render_run` 184 B (без
  массивов `row1` на стеке).
- Release: `layout.lock release:ok`, 0 предупреждений компилятора,
  `psp-fixup-imports` чисто.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce` | PASS (Step 1.6 прогон, код шага их не меняет) |
| `test_lowlat_policy`, `run_ff_tests` | PASS (Step 1.6 прогон, код шага их не меняет) |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `53871c5ca69dece189cba787ad93e937262f8bd1aca8e814f2ba39e293e1ed5c` |
| `gbadhoc_me.prx` | 165 670 B, SHA256 `5fd7203bb7b277a74e63efc56caca1d750f3f8aedb2d802d31582b52224a41fd` |
| `gpsp_adhoc.elf` | 7 596 136 B, md5 `4b2900d2de78ee32ebac6a0c4544b814` |
| `layout.lock` | `release:ok`, без `--spend-page` и без правки анкеров |
| PSP-1000 boot heap | 11 113 884 B (без изменений) |
| `psp-fixup-imports` / предупреждения | чисто / 0 |

## Шаг 1.8 — noinline-изоляция 2x-ядер на ME, горячая середина reverse-AA, кольцо профайлера 256

Замеры Шага 1.7 на PSP Street: reverse-aa 29.60 -> 24.15 мс, но crisp 2x
9.26 -> 12.31 мс. Причина: три ядра заинлайнились в одну 7.5 KB функцию
`me_render_run` с кадром 184 B, и GCC начал спиллить регистры в горячих
циклах.

- `me_render_glue.cc`: вызовы ядер вынесены в три `static noinline`
  обёртки (`me_run_scale2x_sharp` / `me_run_crisp2x` /
  `me_run_reverse_aa2x`); каждое ядро получает весь регистровый файл MIPS и
  компактный код. `me_render_run`: 7 560 -> 2 092 B, кадр 184 -> 64 B.
- `scale2x.h`, reverse-AA: горячая середина `x = 2 .. src_w - 4` без
  проверок границ; `D1 D E F F1` скользят (одно чтение `re[x + 3]` на
  пиксель); края `x = 0, 1` и `x = src_w - 3 .. src_w - 1` идут общим путём с
  клампингом, при `src_w < 6` общий путь на весь ряд. `raa_ch` всегда
  инлайнится и возвращает 64-битную пару.
- `crisp 2x`: в середине строки `E` тоже скользит (одно чтение `re[x + 1]`
  на пиксель, без повторного `re[x]`).
- Профайлер Шага 1.6: кольцо `mer_prof_log` 64 -> 256 записей (маска
  `& 255`, порог 256) — ~8.5 минут без перезаписи; значения чипа капнуты на
  99.9 мс (окно опроса и так 100 мс), поэтому формат гарантированно влезает.

### psp-objdump по ME PRX (SP)

| функция | размер | кадр | lw/sw от `$sp` в горячем x-цикле | jal в цикле | min/max |
|---|---:|---:|---:|---:|---:|
| `me_render_run` | 2 092 B | 64 B | 0 | 0 в пиксельных циклах (11 jal в общем цикле рендера: `me_copy_span`, `me_replay_lines`, обёртки ядер, `memset`) | 0 |
| `me_run_scale2x_sharp` | 1 392 B | 56 B | 0 | 0 | 0 (в sharp нет clamp/abs) |
| `me_run_crisp2x` | 1 476 B | 96 B | 0 | 0 | 18 |
| `me_run_reverse_aa2x` | 8 152 B | 264 B | 0 | 0 | 171 |

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (все три ядра против эталонов `b06a11b`, 1x1..9x9, 240x160, 260x4, +1 края, канарейки, ASan/UBSan) | PASS |
| `video_buffers` (весь набор) | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `f62000c3edf3f8fda564a301f22bdbf65efd65b80d87a94fa1766657e775cd54` |
| `gbadhoc_me.prx` | 171 246 B, SHA256 `d540fefc46207f8e1ebce987d96306512043990cc273cd4c140c77537a3d13a4` |
| `gpsp_adhoc.elf` | 7 597 344 B, md5 `9ec5abb91d3a43ac532b62ed1d413138` |
| `layout.lock` | `release:ok`, без `--spend-page`; перезаписан анкер `pace_frame` (0x0740 -> 0x07ac); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 113 884 B (без изменений) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.9 — гибрид ME 1x + GE 2x для crisp, пропуск 1x-копии для sharp/RAA

- `scale2x.h`: `crisp2x_val()` (общая SWAR-формула) и `crisp1x_rgb565()`:
  crisp-цвет в 1x-строку; на ME запись кэшируемая (`cache 0x18/0x1b`, claim
  только целых линий, flush всех затронутых — padding 8-й линии сохраняется),
  нечётная ширина обрабатывается отдельным 16-битным хвостом.
- `me_render_glue.cc`: `me_run_crisp1x()` (noinline) для `ME_SCALE2X_CRISP`:
  гибридный проход вместо 1x-копии + 2x-ядра; 2x-буфер не трогается
  (`scale2x_out` может быть 0). Для `SHARP`/`RAA` с `d->out == 0` (хост
  просит кадр только в 2x) 1x-копия пропускается, `sum = 0`, сразу 2x-ядро.
- Host (`merend.*`): `g_mer_stage_1x_valid[2]`; `fill_desc` отдаёт `out = 0`
  для sharp/RAA на собственной стадии (не rewind-слот), для crisp передаёт
  `en = CRISP`, `out = stage`, `scale2x_out = 0`. При `!1x_valid` холодный
  `mer_stage_1x_from_2x()` (`.text.fe_cold2`, noinline) восстанавливает 1x из
  2x — в `me_rend_presenting()` и в `me_rend_present()` перед 1x-показом.
- `video_psp.c`: `sharp_draw()` обслуживает и `VID_SMOOTH_CRISP2X` (GE
  nearest-2x в sharp-target + linear на экран; при 2x прямой nearest):
  2x2-блоки crisp однородны, поэтому это в точности его 2x-картинка без
  307 КБ записи в 2x-буфер. CPU-fallback crisp остаётся на `crisp2x_rgb565`.
- `test_scale2x.c`: `crisp1x_rgb565` против `crisp2x_rgb565` в каждой
  `(2x, 2y)`, проверка `out_sum` и нетронутого padding'а (1x1, 5x4, 17x7,
  240x160, случайные палитры, ASan/UBSan).

### psp-objdump (ME PRX, SP)

| функция | размер | кадр | lw/sw от `$sp` в горячем цикле | jal в цикле | min/max |
|---|---:|---:|---:|---:|---:|
| `me_render_run` | 2 420 B | 80 B | 0 | 8-9 в общем цикле рендера (не пиксельные) | 0 |
| `me_run_scale2x_sharp` | 1 392 B | 56 B | 0 | 0 | 0 |
| `me_run_crisp2x` | 1 432 B | 96 B | 0 | 0 | 18 |
| `me_run_crisp1x` | 964 B | 72 B | 0 | 0 | 12 |
| `me_run_reverse_aa2x` | 8 152 B | 264 B | 0 | 0 | 171 |

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (+ crisp1x), `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce` | PASS |
| `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `c531b01f3f13cbba6abcd818a441720a40622eb02bc44b8f1c24524b7b131896` |
| `gbadhoc_me.prx` | 172 502 B, SHA256 `3e11c58b59636709377b1c1d67542964c73b4e21e3a9737e2b8e3e57fccbe227` |
| `gpsp_adhoc.elf` | 7 598 324 B, md5 `0dc04b66e1f14085aa9eca32d0a16a22` |
| `layout.lock` | `release:ok`, без `--spend-page`; перезаписаны `size frame_loop` (22656 -> 22616) и `pace_frame` (0x07ac -> 0x08bc); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 113 884 B (без изменений) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.10 — reverse-aa 2x удалён, crisp1x оптимизирован

- Reverse-AA 2x удалён полностью: `raa_ch` и `reverse_aa2x_rgb565` из
  `scale2x.h` (ставший ненужным `s2x_abs` тоже), `ME_SCALE2X_RAA` из
  `me_mbox.h`, `me_run_reverse_aa2x` и его `case` из `me_render_glue.cc`,
  `VID_SMOOTH_REVERSE_AA` из `video_psp.h` (`VID_SMOOTH_MODES = 5`:
  nearest, bilinear, sharp bilinear, scale2x sharp, crisp 2x), ветки в
  `video_psp.c`, `ui_psp.c`, `merend.d` и тестах. `ME_MBOX_VERSION = 3` и
  `me_render_desc` (68 B) не менялись.
- Старый CONFIG.INI: `smooth >= 5` клэмпится в nearest (`pdisp_clamp`),
  `smooth_alt` вне диапазона чинится в -1 (`PCFG_CHK`) — без выхода за
  границы массива.
- `crisp1x_rgb565`: сумма копится локально и один раз добавляется в
  `*out_sum`; края пары (первая, последняя и нечётный хвост) идут общим
  путём; горячая середина работает 32-битными парами — одно чтение
  `re32` на 2 пикселя, скользящие `D0`/`E`/`next`, плоская пара
  копируется без распаковки; `crisp2x_val` переведён на тождественную
  форму `(20*e - sum) >> 4`.
- Профайлер Шага 1.6 (`prof_phase`, `me_prof.csv`) не тронут.

### psp-objdump (ME PRX, SP)

| функция | размер | кадр | lw/sw от `$sp` в горячем цикле | jal в цикле | min/max |
|---|---:|---:|---:|---:|---:|
| `me_render_run` | 2 380 B | 80 B | 0 | 7-9 в общем цикле рендера (не пиксельные) | 0 |
| `me_run_scale2x_sharp` | 1 392 B | 56 B | 0 | 0 | 0 |
| `me_run_crisp2x` | 1 444 B | 88 B | 0 | 0 | 18 |
| `me_run_crisp1x` | 2 728 B | **0 B** (без кадра) | 0 | 0 | 48 |
| `me_run_reverse_aa2x` | — | — | удалён | — | — |

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (crisp1x против crisp2x на 1x1/5x4/17x7/240x160, `out_sum`, padding, ASan/UBSan) | PASS |
| `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `1fb100c21a2f8025c19e3bf047b7f06d36e9f5206867461dd991041329364f0e` |
| `gbadhoc_me.prx` | 166 070 B, SHA256 `1695f8d37b6dbe3293d1179f8ba9d14ffcda8f729e3d43af97ffa3276abc1df1` |
| `gpsp_adhoc.elf` | 7 588 676 B, md5 `5d165e5b7f3da2f46f404378626798bc` |
| `layout.lock` | `release:ok`, без `--spend-page`; перезаписан `pace_frame` (0x08bc -> 0x0874); аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 113 884 B (без изменений) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.11 — crisp 2x удалён, scale2x sharp оптимизирован

- Crisp 2x удалён полностью: `crisp2x_val/px/rgb565` и `crisp1x_pair/
  rgb565` из `scale2x.h` (и ставший ненужным `s2x_clamp`), `ME_SCALE2X_CRISP`
  из `me_mbox.h`, `me_run_crisp1x/me_run_crisp2x` и ветки в
  `me_render_glue.cc`, `VID_SMOOTH_CRISP2X` из `video_psp.h`
  (`VID_SMOOTH_MODES = 4`: nearest, bilinear, sharp bilinear, scale2x
  sharp), ветки в `video_psp.c` (`sharp_draw` снова обслуживает только
  `VID_FILTER_SHARP`), `ui_psp.c`, `merend.d` и тестах.
  `ME_MBOX_VERSION = 3`, `me_render_desc` 68 B.
- Старый CONFIG.INI: `smooth >= 4` клэмпится в nearest (`pdisp_clamp`),
  `smooth_alt` вне диапазона чинится в -1 (`PCFG_CHK`).
- `scale2x_sharp_rgb565`: убрана 64-битная упаковка (`s2x_sharp_px` пишет
  прямо в `o0[x]`/`o1w[x]`), добавлен плоский fast-path пар по
  `rb32[i] == rh32[i]` (одно 32-битное чтение `re` на 2 пикселя и копия
  `ee` в обе строки), края и нечётный хвост идут общим путём с клампингом.
- Профайлер Шага 1.6 (`prof_phase`, `me_prof.csv`) не тронут.

### psp-objdump (ME PRX, SP)

| функция | размер | кадр | lw/sw от `$sp` в горячем цикле | jal в цикле | min/max |
|---|---:|---:|---:|---:|---:|
| `me_render_run` | 2 176 B | 64 B | 0 | 7 в общем цикле рендера (не пиксельные) | 0 |
| `me_run_scale2x_sharp` | 1 644 B | 80 B | 0 | 0 | 0 |
| `me_run_crisp2x`, `me_run_crisp1x`, `me_run_reverse_aa2x` | — | — | удалены | — | — |

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x` (sharp против эталона, случайные/плоские/диагонали/шахматка, 1x1..9x9, 240x160, 260x4, ASan/UBSan) | PASS |
| `video_buffers` (весь набор, `VID_SMOOTH_MODES == 4`) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 407 869 B, SHA256 `f0be8cd6629b086bd40276e112dee9a7ebe8d2a1da7385143a20899e785b27a3` |
| `gbadhoc_me.prx` | 161 918 B, SHA256 `2f6e9978839694732e472f0f480d8e58012e1df689334d2f3c69007dd4c115b9` |
| `gpsp_adhoc.elf` | 7 575 872 B, md5 `e2109bee5253d8edd4494f3305f5b928` |
| `layout.lock` | `release:ok`, без `--spend-page`; перезаписаны `size frame_loop`, `pace_frame`, `netpacket_iface` через `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 1.12 — диагностический профайлер снят; Этап 1 закрыт

- Удалён профайлер Шага 1.6 целиком: `prof_phase` и его паддинг из
  `me_mbox` (ящик снова 64 B, `ME_MBOX_VERSION = 3`), записи фаз в
  `me_render_glue.cc`, `me_host_prof_phase()` / `me_host_cmd_seq()`,
  `mer_prof_rec` / кольцо / состояние / текст, `mer_prof_sample()` /
  `mer_prof_text()` / `mer_prof_flush_csv()`, их вызовы, суффикс
  `ME ... ms` в FPS-чипе и заглушки в тестах. `me_render_desc` 68 B не
  менялся.
- Не тронуты: оптимизированный `scale2x_sharp_rgb565`, пропуск 1x-копии
  (`d->out = 0` для 2x-only кадров), кэшируемая запись 2x
  (`cache 0x18/0x1b`) и 4 режима сглаживания (nearest, bilinear, sharp
  bilinear, scale2x sharp).

### Этап 1: итоговые замеры на PSP Street (Metroid Fusion, бюджет 16.74 мс)

| Режим | Кадр | fps | Примечание |
|---|---:|---:|---|
| sharp bilinear | 10.71 мс | 59 | out 0.87 мс |
| scale2x sharp | 14.70 мс | 58-59 | x2 4.86 мс, запас +2.04 мс |

### Результаты

| Что | Значение |
|---|---|
| `test_scale2x`, `video_buffers` (весь набор) | PASS |
| `test_psp_runtime`, `test_sleep_holds`, `test_sleep_quiesce`, `test_lowlat_policy`, `run_ff_tests` | PASS |
| `EBOOT.PBP` | 3 407 869 B, SHA256 `cd949d16b8b2784bc42d859e4f4a83e6b421b7a3cef68113ad2a1cc5385a1c20` |
| `gbadhoc_me.prx` | 161 854 B, SHA256 `35b682b00e6aa4d9909bc8c40e35188f3471bbc017b92d0e02bc1c0a5cb0f456` |
| `gpsp_adhoc.elf` | 7 571 440 B, md5 `d256f5f75d396b718e9712ddb98887ce` |
| `layout.lock` | `release:ok`, без `--spend-page`; `size frame_loop` и `pace_frame` перезаписаны `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 130 268 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |


## Шаг 2.1 — ночной фильтр, шорткат Night filter, точная батарея PSP Street

### Ночной фильтр синего света

- `config_psp.h/.c`: поле `night_tint` (0 = Off, 1..10 = 10..100 %, ключ
  `night_tint`), поле `batt_disp` (0 Percent, 1 Voltage, 2 Both, ключ
  `batt_disp`); поле `smooth_alt` и его ключ удалены (старый `smooth_alt`
  в CONFIG.INI просто не читается). Оба новых поля клампятся при загрузке
  и проверяются `pcfg_validate` перед записью.
- `video_psp.h/.c`: `vid_set_night_tint()` / `vid_night_tint()` с клампом
  0..10. `vid_swap()` перед подменой кадра вызывает холодный
  `night_tint_pass()` (`noinline`, `.text.fe_cold2.night`, `-Os`) только
  при уровне > 0 — при Off один branch, никакого GU-списка.
- Проход рисует мультипликативный квад 480x272 (`GU_SPRITES`,
  `GU_COLOR_8888`, без текстуры) поверх текущего draw buffer:
  `sceGuBlendFunc(GU_ADD, GU_DST_COLOR, GU_ZERO, 0, 0)`, то есть ровно
  `Src * Dst`. Кривая: R = 255, G = 255 - 8*level, B = 255 - 17*level;
  на 10 это (255, 175, 85), тёплый янтарь ~2700 K. Чёрный остаётся
  чёрным (0 * Src = 0), относительный контраст сохраняется.
  После квада восстанавливаются blend (off, alpha-пара оверлея), TexFunc
  RGB replace и TexWrap clamp, затем список закрывается и синхронизируется.
- Подсекция `.text.fe_cold2.night` добавлена в `cold_tail.ld`
  (`*(.text.fe_cold2.*)`): один нужный проход не тянет в host-линк весь
  холодный хвост.
- Меню Display: строка `Blue-light filter` (Off, 10 %..100 %), живой
  предпросмотр через `vid_set_night_tint`, сохранение в конфиг.

### Шорткат Night filter

- `CTL_SC_SMOOTH` / `bind_smooth` / `CTL_FIRE_SMOOTH` заменены на
  `CTL_SC_NIGHT` / `bind_night` / `CTL_FIRE_NIGHT`, подпись
  `Night filter`; по умолчанию не назначен. Строка Controls
  (`CTL_ROWS`) обновлена.
- `ui_night_toggle()` (ui_psp.c): если фильтр включён — запоминает уровень
  в `g_night_last` и выключает; если выключен — включает
  `g_night_last`, иначе `g_pcfg.night_tint`, иначе 50 %. Цикл шортката
  показывает `osd_toast_drop(); osd_toast("Night filter: ...")` и НЕ пишет
  CONFIG.INI. Старый `g_smooth_alt_on` удалён.

### Батарея PSP Street

- `batt_volt_to_pct(mv, plugged, charging)` — чистая функция в
  `config_psp.h`: кусочно-линейная 1S Li-Ion кривая
  3450→0, 3620→10, 3700→25, 3760→45, 3840→65, 3950→85, 4120→100 с
  клампом 0..100; при зарядке +80 мВ к напряжению, и при `charging > 0`
  потолок 99 %.
- `batt_poll()` (ui_psp.c): `scePowerGetBatteryVolt()` в 2500..4500 мВ
  сглаживается EMA `(mv*3 + new + 2)/4` (первые показания берутся как
  есть), процент считается по кривой, `have` — `scePowerIsBatteryExist()`.
  При `mv <= 0` или мусоре (PPSSPP, нет датчика) — прежний fallback на
  `scePowerGetBatteryLifePercent()`. `GPSP_PERF_RIG` / `g_batt_fake`
  работают как раньше.
- `ov_battery()`: `txt[20]`, формат по `batt_disp` — `74%`, `3.92V`
  (fallback на `%` без датчика) или `74% 3.92V`. Ячейка, её заливка и
  красный цвет при `pct <= BATT_LOW` по-прежнему по проценту.
- Меню Display: строка `Battery display` (Percent / Voltage / Both).
- `psp_display_apply("boot")` после загрузки конфига применяет
  сохранённый `night_tint`.

### Тесты

- `test_display_profiles.c`: калибровочные точки, интерполяция, клампы,
  монотонность 3400..4200, сдвиг при зарядке, потолок 99 %.
- `test_ctl_map.c`: `CTL_SC_NIGHT` / `bind_night` / `Night filter`.
- `test_video_buffers.c` / `test_video_capture.c`: заглушки GU для
  холодного ночного прохода.
- `test_ff_pipeline.c`: `ff_gate_t g = { 0 }` (у `resyncs` накопительная
  семантика, а `ff_gate_arm` её не обнуляет; на gcc 13 неинициализированный
  стек падал и на HEAD).

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles` с кривой батареи) | PASS |
| `ctl_map` (вкл. `test_ctl_chips`) | PASS |
| `sleep_power` (вкл. `test_psp_runtime`) | PASS |
| `ff` (вкл. `run_ff_tests`, `test_lowlat_policy`) | PASS |
| `fe_readme` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `49860a520dc05374cccb3868a7ecb314d7bede85bf15ff9318f5864cca5efbaf` |
| `gbadhoc_me.prx` | 161 854 B, SHA256 `35b682b00e6aa4d9909bc8c40e35188f3471bbc017b92d0e02bc1c0a5cb0f456` |
| `gpsp_adhoc.elf` | 7 583 568 B, md5 `24a5b9c820eceefcbc2ecc0d8852219f` |
| `layout.lock` | `release:ok`, без `--spend-page`; `write` перезаписал анкеры `size frame_loop` 22484→22344, `pace_frame` 0x0450→0x0480, `netpacket_iface` 0x1f38→0x1f48; аппаратный A/B — за рамками задачи |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 2.2 — фикс ночного фильтра, батарея Both/EMA, боковой индикатор, аппаратная яркость

### Ночной фильтр

- `night_tint_pass()`: `sceGuBlendFunc(GU_ADD, GU_ZERO, GU_FIX, 0, col)`
  заменён на `(GU_ADD, GU_FIX, GU_FIX, 0x00000000u, col)`. В GE фактор 0
  (GU_ZERO) в слоте источника означает GU_DST_COLOR, поэтому прежняя
  формула была Dst + Dst*col и выжигала экран в белый; теперь строго
  `0 + Dst * col`.

### Батарея в шапке меню

- `batt_poll()`: EMA напряжения `(mv*7 + new + 4)/8`; при `!plugged`
  процент может только снижаться от предыдущего замера (`have_pct`),
  при зарядке ограничение сбрасывается. Fallback на firmware-процент
  сохранён.
- `ui_batt_read(pct, mv, plugged)` (ui_psp.h/.c): общее чтение для шапки и
  бокового OSD; `mv` = 0 без датчика.
- `batt_text()` один для шапки и ширины; `ov_battery_w()` считает полную
  ширину (текст + иконка + зазор + молния). `ov_cluster_text()` ставит
  бейдж левее `max(room_w, batt_w)`, поэтому `"75% 3.90V"` в режиме Both
  больше не выталкивается за строку.

### Боковой индикатор батареи

- `config_psp.h/.c`: `batt_osd` (0 Off, 1 Top-Left, 2 Top-Right,
  3 Bottom-Left, 4 Bottom-Right; ключ `batt_osd`), строка
  `Side battery` в Display рядом с `Battery display`.
- `batt_osd.h` (новый, чистый C): мини-шрифт 5x7 только для
  `0-9 . % V` (глиф 5 px + 1 px зазор, точка 2 px + 1), ширина строки
  (`"75%"` 17, `"100%"` 23, `"3.90V"` 26), геометрия с полями >= 4 px по
  горизонтали и 8 px по вертикали, монотонный разряд.
- `video_psp.c`: `vid_side_bar_px(w, h)` — ширина боковой полосы для
  текущего масштаба; 0 вне 1x/Fit (Stretch и 2x полос не оставляют).
- `osd_psp.c`: холодный `osd_side_batt()` (`.text.fe_cold2.osdbatt`,
  `noinline`) рисует одну или две центрированные строки по `batt_disp`,
  с полупрозрачной тёмной подложкой, серым текстом, зелёным при зарядке
  и красным при `pct <= 15 && !plugged`. Только в игре и только когда
  полоса >= 32 px; `osd_draw()` просыпается и от одного `batt_osd`.

### Аппаратная яркость подсветки

- `config_psp.h/.c`: `brightness` (0..100, ключ `brightness`), шкала из
  17 значений `0,1,2,3,4,5,7,10,15,22,30,40,52,64,76,88,100`
  (`pcfg_bright_step`), строка `Brightness` в Display с живым применением.
- `me_mbox.h`: в конец `me_mbox` добавлены `bright_req`, `bright_seq`,
  `bright_ack`, `bright_orig`; `ME_MBOX_VERSION` остался 3, экспортов нет.
- `me/main.c`: `module_start` читает `sceDisplayGetBrightness` (fallback
  44), пишет `bright_orig`, запускает kernel-поток `me_bright_thread`
  (стек 2 КБ, приоритет 0x30, опрос 50 мс). Поток применяет жёстко
  клампленный 1..100 через `sceDisplaySetBrightness(lv, 0)` или
  возвращает исходный уровень при 0; после resume (`me_sysevent`) ручной
  уровень переприменяется. `module_stop` останавливает и удаляет поток и
  восстанавливает исходную яркость.
- `me/Makefile`: `LIBS = -lpspdisplay_driver -lpspkernel`
  (`sceDisplayGet/SetBrightness` найдены `psp-nm` в
  `libpspdisplay_driver.a` закреплённого образа pspdev).
- `me_host.h/.c`: `me_host_set_brightness()` обновляет mailbox
  (`bright_req`, `bright_seq`), а до загрузки ME копит
  `g_pending_bright` и применяет его сразу в `me_host_init()`.
- `fe/boot.inc.c`: после загрузки конфига `me_host_set_brightness(
  g_pcfg.brightness)`.

### Тесты

- `test_display_profiles.c`: ширина мини-шрифта, геометрия во всех
  четырёх углах для полос 36/120 px, отказ при 20 px, монотонный разряд,
  шкала яркости (17 шагов, перенос в обе стороны).

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`) | PASS |
| `ctl_map` (вкл. `test_ctl_chips`) | PASS |
| `sleep_power` (вкл. `test_psp_runtime`) | PASS |
| `ff` (вкл. `run_ff_tests`, `test_lowlat_policy`) | PASS |
| `fe_readme` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `eff4cc310da63c980714facd006fac921ffc75486c3cd2dd47953f87447423a0` |
| `gbadhoc_me.prx` | 163 154 B, SHA256 `4b1ef1d715f42e268ec7528c6dde97193675aa5e79a025f5fa34ddd88a7a59d7` |
| `gpsp_adhoc.elf` | 7 595 160 B, md5 `3cb87b5f72429f4a270a2e0042634d7a` |
| `layout.lock` | `release:ok`, без `--spend-page`; `write` перезаписал анкеры `pace_frame` 0x0480→0x0488 и `netpacket_iface` 0x1f48→0x0020 (переход через границу 8 KiB-страницы); `size frame_loop` не менялся |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 2.3 — подписи фильтра, боковой OSD только в игре, EMA ×8 и batt_log, гибридная яркость

### Ночной фильтр

- `pcfg_night_name()` (config_psp.c): `Off`, `1` .. `10` с клампом.
  Строка Display и тост шортката показывают её, без процентов.

### Боковой индикатор батареи

- `osd_side_batt()` возвращается сразу при `ui_active()`: индикатор
  рисуется строго на игровых кадрах, а меню, пауза и оверлеи его прячут.

### EMA без мёртвой зоны и batt_log.csv

- `batt_ema_step()` (batt_osd.h) держит дробную часть в `mv_fp` (×8):
  `mv_fp += raw - ((mv_fp + 4) >> 3); mv = (mv_fp + 4) >> 3;`. Ошибка
  берётся от ОКРУГЛЁННОГО значения: с `mv_fp >> 3` аккумулятор мог
  остановиться на дроби, где целая часть уже равна raw, и залипнуть
  навсегда. Шаг −1 мВ теперь виден не позже пятого замера и сходится
  точно.
- `batt_log.csv` (`.text.fe_cold2.battlog`, `noinline`): раз в 60 с, только
  для реальной батареи и не в harness-fake, строка
  `elapsed_s,raw_mv,ema_mv,our_pct,fw_pct,plugged,charging,bright`;
  `fopen("a")` + `fprintf` + `fclose` каждый раз, чтобы строки пережили
  внезапное отключение.

### Гибридная яркость

- Шкала: `System` (0) и `5..100` с шагом 5 (21 ступень); старые значения
  CONFIG.INI снапаются в ближайшую ступень (`pcfg_bright_snap`).
- `pcfg_bright_layers()` (config_psp.h):
  - System: PWM 0, dim 255;
  - >= 30 %: PWM `30 + ((b-30)*58 + 35)/70` (30..88), dim 255;
  - 5..25 %: PWM 30, dim `52 + (b-5)*8` (52..212).
- `me_bright_set()` в PRX дополнительно жёстко клампит ручной PWM в
  30..88 (System восстанавливает `g_bright_orig`).
- `vid_set_night_dim()` (video_psp.c, кламп 52..255, по умолчанию 255)
  слит с ночным фильтром в один проход:
  `r = dim; g = ((255-8*lv)*dim+127)/255; b = ((255-17*lv)*dim+127)/255;`
  `col = 0xFF000000 | (b<<16) | (g<<8) | r`. `vid_swap()` вызывает проход
  при `night_tint != 0 || dim < 255`.
- `ui_brightness_apply()` применяет оба слоя сразу; её зовут загрузка
  конфига (boot), строка Brightness и повторный `me_host_init` через
  сохранённый PWM.

### Тесты

- `test_display_profiles.c`: 21 ступень яркости, снап старых значений,
  `(pwm, dim)` на каждой ступени, окно PWM 30..88, точные края
  30/100/5/25; сходимость EMA при шаге −1 мВ (не позже 5 замеров, затем
  точно 3899); подписи `Off, 1..10`.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`) | PASS |
| `ctl_map` (вкл. `test_ctl_chips`) | PASS |
| `sleep_power` (вкл. `test_psp_runtime`) | PASS |
| `ff` (вкл. `run_ff_tests`, `test_lowlat_policy`) | PASS |
| `fe_readme` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `0e87d49183e86f13ba5b8391772454389fe91626a3463c1391286605a86e4a71` |
| `gbadhoc_me.prx` | 163 202 B, SHA256 `8b8cac86e686597a5952be6e9368db4a072fd22b32bfe463ef561341adbfb4c5` |
| `gpsp_adhoc.elf` | 7 602 232 B, md5 `f5dccec9f4a4b788ee5a64577bb4295f` |
| `layout.lock` | `release:ok`, без `--spend-page`; `write` перезаписал `size frame_loop` 22344→22340 и `netpacket_iface` 0x0020→0x0008; `pace_frame` остался 0x0488 |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 2.4 — настройки 6/8, шорткаты яркости, единая боковая плашка Батарея + FPS

### Настройки 6 / 8

- `SET_*` перестроен: Display ровно шесть строк (`Video scale`,
  `Smoothing`, `Screen effect`, `Colour`, `Ambient bars`, `Blue-light
  filter`), System ровно восемь (`Volume`, `Brightness`, `CPU clock`,
  `FPS counter`, `Battery display`, `Side battery`, `Theme`,
  `Menu style`). `set_label` идёт строго в порядке enum, `set_cat_first`
  не менялся; `SET_SHARE`, `SET_JOIN`, `SET_NETWORK` остались последними
  ради `layout.lock`.
- `set_cat_info`: Display «The picture, per console, and night filter.»,
  System «Sound, brightness, clock, FPS, battery, theme, menu.».

### Шорткаты яркости

- Новые действия `CTL_SC_BRIGHT_DN` / `CTL_SC_BRIGHT_UP` (ключи
  `bind_bright_dn` / `bind_bright_up`, метки `Brightness -` /
  `Brightness +`, по умолчанию 0) и флаги `CTL_FIRE_BRIGHT_DN/UP`
  (фронт `ctl_edge` с учётом `ctl_yields`).
- `ui_brightness_nudge(dir)`: шаг 5 %, жёсткие упоры 5 и 100 без
  зацикливания; из System (0) вниз включает 25 %, вверх 50 %.
  Применяется сразу (`ui_brightness_apply`), CONFIG.INI не пишется.
- В цикле игры оба шортката показывают `osd_toast_drop()` +
  `"Brightness %d%%"`.

### Единая боковая плашка: батарея + FPS

- Мини-шрифт (`batt_osd.h`) получил `F` (5 px) и `/` (4 px).
- `batt_fps_compact()`: первое целое, затем `F` или `/drw`, когда
  эмулируемый и нарисованный FPS различаются: `"60(60) fps"` → `"60F"`,
  `"59 fps"` → `"59F"`, `"44(21) fps"` → `"44/21"` (`"44/21"` = 28 px,
  влезает в 36 px полосу с полями 4 px).
- `osd_side_batt()` теперь возвращает `int`: рисует одну общую тёмную
  плашку (поля 2 px) с батареей и, если FPS влезает по `batt_osd_x`,
  строкой FPS. Верхние углы: батарея сверху, FPS ниже через 3 px;
  нижние: FPS сверху, батарея прижата к нижнему краю. Возвращает 1,
  когда FPS ушёл в плашку.
- `osd_draw_body()` вызывает плашку до стандартного верхне-левого
  FPS-блока и не рисует большой `chip_fps_txt`, если плашка его забрала.
  При `batt_osd = 0`, `bar < 32` (Stretch / 2x) или `ui_active()` всё
  работает как раньше.

### Тесты

- `test_display_profiles.c`: компактный FPS и его ширина в 36 px,
  подписи Off/1..10 уже покрыты.
- `test_ctl_map.c`: ключи/метки/дефолты и срабатывание
  `CTL_SC_BRIGHT_DN/UP`, порядок «Night, Brightness -, Brightness +,
  turbo».

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`) | PASS |
| `ctl_map` (вкл. `test_ctl_chips`) | PASS |
| `sleep_power` (вкл. `test_psp_runtime`) | PASS |
| `ff` (вкл. `run_ff_tests`, `test_lowlat_policy`) | PASS |
| `fe_readme` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `645328da95b18888e42ccf94bca99cab2650f317f9f6c7581fe0c1b5e48d8d27` |
| `gbadhoc_me.prx` | 163 202 B, SHA256 `8b8cac86e686597a5952be6e9368db4a072fd22b32bfe463ef561341adbfb4c5` (не менялся) |
| `gpsp_adhoc.elf` | 7 607 224 B, md5 `bc5ceef3d8209060c82e3b5da440b86d` |
| `layout.lock` | `release:ok`, без `--spend-page`; `write` перезаписал `size frame_loop` 22340→22400 и `netpacket_iface` 0x0008→0x0030; `pace_frame` остался 0x0488 |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 2.5 — калибровка кривой PSP Street, удаление batt_log.csv; Этап 2 закрыт

### Кривая батареи

- `batt_volt_to_pct()` (config_psp.h) переведена на 10 откалиброванных
  точек непрерывного разряда PSP Street (152 мин на 100 % яркости,
  `4050 -> 3500 мВ`, ступеньки Syscon 50–100 мВ, `batt_log.csv`):
  `3450→0, 3500→5, 3600→15, 3650→28, 3700→48, 3800→69, 3900→84,
  4000→92, 4050→97, 4100→100`, линейная интерполяция. Ниже 3450 строго
  0 %, выше 4100 строго 100 %.
- Сдвиг `+80 мВ` при зарядке и потолок 99 % при `charging > 0` не
  менялись.

### Удаление временного логгера

- `batt_log()` и счётчики `g_batt_log_last` / `g_batt_log_s` удалены из
  ui_psp.c вместе с вызовом из `batt_poll()`; поля `raw_mv` и `fw_pct`
  убраны из `g_batt` (остались `t_us`, `have`, `pct`, `plugged`, `mv`,
  `mv_fp`, `have_mv`, `charging`, `have_pct`). Fallback на firmware
  процент читает `scePowerGetBatteryLifePercent()` напрямую.
- `batt_log.csv` упоминаний в cutlist/README не было.

### Тесты

- `test_display_profiles.c`: все десять узлов точно, клампы 3449/4101,
  интерполяция (`3750` = 58, `3550` = 10), монотонность 3400..4200
  шагом 10 мВ, сдвиг зарядки и потолок 99 %, `3370` при зарядке = 0.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`) | PASS |
| `ctl_map` (вкл. `test_ctl_chips`) | PASS |
| `sleep_power` (вкл. `test_psp_runtime`) | PASS |
| `ff` (вкл. `run_ff_tests`, `test_lowlat_policy`) | PASS |
| `fe_readme` | PASS |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `59ece17ef1f783f576d6ff66e74f961683ba5b247a29dcd3aa52883bef7c6d07` |
| `gbadhoc_me.prx` | 163 202 B, SHA256 `8b8cac86e686597a5952be6e9368db4a072fd22b32bfe463ef561341adbfb4c5` (не менялся) |
| `gpsp_adhoc.elf` | 7 602 180 B, md5 `76d8b4e252eaa7ef10144d98bd49622d` |
| `layout.lock` | `release:ok`, без `--spend-page`, 77 записей, 0 отличий |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

Этап 2 (визуальные и OSD-настройки) закрыт: ночной фильтр, батарея,
боковой OSD, яркость и шорткаты.

## Шаг 3.0 — временный профайлер Main CPU vs ME vs GE (perf_log.csv)

Ветка `psp-perf-mod` от `psp-visual-mod` (`5031a14`): начало Этапа 3 (скорость).
`psp-visual-mod` не трогается, весь Этап 3 коммитится и пушится в
`origin/psp-perf-mod`.

### Что измеряется

Лёгкий временный профайлер только в `EBOOT.PBP` (`gbadhoc_me.prx` не менялся),
чтобы на реальной PSP Street на 222 и 333 МГц видеть точный расклад времени
кадра между главным CPU, Media Engine и GE. Раз в секунду, только в игре
(`!ui_active()`), в `perf_log.csv` рядом с EBOOT дописывается строка, и файл
сразу закрывается (как `batt_log.csv`: строки переживают выключение консоли).
При открытом меню окно сбрасывается, строки не пишутся, пауза не растягивает
средние. Все времена — целые микросекунды (`sceKernelGetSystemTimeLow()`),
суммы за окно делятся на число кадров.

| Колонка | Значение |
|---|---|
| `t_s` | прошедшие секунды записи (1, 2, 3, ...) |
| `mhz` | реальная частота `scePowerGetCpuClockFrequency()` (222 / 333) |
| `smooth` | текущий режим сглаживания `g_pcfg.smooth` (0..3) |
| `emu_fps` / `drw_fps` | эмулированные / отрисованные кадры за секунду |
| `core_us` | среднее время главного CPU в `fe_host_run_frame()` за вычетом `me_wait_us` |
| `me_wait_us` | среднее ожидание ME (retire `done_seq` + `input_seq`) |
| `me_busy_us` | средняя занятость ME от post до первого `done_seq == cmd_seq` |
| `gu_us` | среднее CPU-время презентации: `me_rend_present` + `vid_swap` + `vid_gu_flush` |
| `smc` / `dma` | дельты `flush_ram_smc` / `flush_ram_dma` за секунду |
| `gba_mode` / `bld_mode` | `DISPCNT & 7` / `(BLDCNT >> 6) & 3`; `-1` для GB/GBC |

### Где живёт код

- `fe/pacing.a.inc.c` — состояние окна `g_perf` и накопители `perf_core_add`,
  `perf_me_wait_add`, `perf_gu_add`, `perf_me_posted`, `perf_me_idle`;
  писатель `perf_log_write` в `.text.fe_cold2.perflog` (`noinline`) без
  единого PSP-вызова (все значения приходят аргументами), поэтому host-сборка
  может собрать его как есть.
- `fe/loop.inc.c` — окно `perf_window_reset` / `perf_window_tick` перед
  `frame_loop` (тик раз в итерацию, в конце), замер обоих вызовов
  `fe_host_run_frame()`, сброс при `ui_active()`, отметка idle в
  vblank-ожидании.
- `fe/merend.d.inc.c` — ожидание retire и input, post, idle в
  `me_rend_retire_if_idle` и `me_rend_frame`, время `vid_gu_flush`.
- `fe/pacing.c.inc.c` — время `vid_swap()` в `lat_swap`.
- `tools/test_lowlat_policy.c`, `tools/test_ff_pipeline.c` — заглушки
  `perf_*` для извлечённых регионов; `tools/refactor/cutlist.txt` и
  `psp/fe/README.md` регенерированы штатными генераторами.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`), `ctl_map`, `sleep_power`, `ff`, `fe_readme` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `0cdd5daf0776d9b33c6492efe8430265195a4cca95405933558fd497a8a13be7` |
| `gbadhoc_me.prx` | 163 202 B, SHA256 `8b8cac86e686597a5952be6e9368db4a072fd22b32bfe463ef561341adbfb4c5` (не менялся) |
| `gpsp_adhoc.elf` | 7 612 608 B, md5 `b9b93219471e3bcba45b0b99bd9579fd` |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.1 — быстрый побитово точный путь Mode 3/4/5 на Media Engine

### Зачем

Замер `perf_log.csv` (Шаг 3.0) на PSP Street для DRIV3R (`mode=4`, `bld=0`):
главный CPU уже укладывается в 60 FPS на 222 МГц (`core_us` 12.0–12.5 мс),
а ME тратит 11.5–12.5 мс на 333 МГц (19.0 мс на 222) на простейший
256-цветный битмап через 122 КБ шаблонного кода `video.cc` + scale2x sharp.

### Быстрый путь

- `psp/me/me_fast_bitmap.h` (новый, header-only, чистый C без PSP-вызовов):
  `mfb_draw()` сначала проверяет кадр ЦЕЛИКОМ, и только если это простой
  статичный BG2-битмап, рисует его напрямую в 240x160 RGB565.
- Условия входа (любое несовпадение — обычный `me_replay_lines`):
  - `log_n == 0` и нет `ME_LOGF_OVERFLOW`;
  - `DISPCNT` одинаков на всех 160 строках: mode 3/4/5, BG2 вкл. (0x0400),
    выключены forced blank (0x80), OBJ (0x1000) и окна (0xE000);
  - `BG2CNT` bit 6 (mosaic) = 0 на всех строках;
  - `BLDCNT == 0` на всех строках (нет цветовых эффектов);
  - `BG2PA == BG2PD == 0x0100`, `BG2PB == BG2PC == 0`, `affine_seed` X/Y = 0,
    и при `ME_AFFINE_LINES` `affine_line[y][0] == 0`,
    `affine_line[y][2] == (y << 8)` для всех y. Именно `y << 8`, а не 0:
    при `PD = 0x100` счётчик Y растёт на строку (`video.cc affine_advance`),
    а проверка ловит mid-frame reload.
  - биты BG0/BG1/BG3 не проверяются: в режимах 3–5 `active_layers` их
    маскирует, на картинку они не влияют.
- Отрисовка повторяет `render_scanline_bitmap` (BLIT-плечо) поверх
  `fill_line_background`: строка начинается с backdrop
  `palette_ram_converted[0]`; Mode 4 пишет `palette_ram_converted[idx]`
  только для ненулевых индексов (палитра уже преобразована в phase 1);
  Mode 3/5 конвертируют прямой цвет через `vcol_raw()` из `video_color.h` —
  та же модель, что у `video_color_direct` в `video.cc`; Mode 5 рисует
  160x128, правый и нижний край остаются backdrop. Mode 4 идёт по 4
  индекса за 32-битное чтение и два 32-битных store; Mode 3/5 — по два
  пикселя за чтение.
- Побитовость при `BLDCNT == 0` держится и в ветке Mode 4 с полупрозрачными
  OBJ (`merge_blend<OBJ_BLEND>`): при нулевых flags `force_blend`/`do_blend`
  невозможны, и merge сводится к тому же `palette_ram_converted[..]`.
- `me_render_glue.cc`: `me_fast_bitmap(cap, me_out)` (`noinline`, 1 332 B в
  PRX) перед `me_replay_lines(cap, NULL, 1)`; если путь отказал, replay как
  раньше. EBOOT-часть не менялась (`layout.lock` без отличий).
- Если DRIV3R держит OBJ включённым для HUD/спидометра, такие кадры уйдут в
  fallback — это сразу видно по `me_busy_us` в `perf_log.csv`. Поддержка
  OBJ поверх быстрого фона — отдельный шаг, если замер покажет нужду.

### Тест

`tools/test_me_fast_bitmap.c` (в наборе `video_buffers`, в обоих пиксельных
форматах): Mode 3/4/5 × страницы 0/1 × NATIVE/GBA/BW против модели того, что
рисует `video.cc` для того же кадра; backdrop; геометрия Mode 5; строка 160
не трогается; отказы: mid-frame log, overflow, OBJ, WIN0/1/OBJ, forced
blank, BG2 off, mode 0/2, смена page bit посреди кадра, `BLDCNT`, mosaic,
`BG2PA/PB/PC/PD`, `BG2X/Y`, per-line reload X/Y.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_scale2x`, `test_display_profiles`, новый `test_me_fast_bitmap`), `ctl_map`, `sleep_power`, `ff`, `fe_readme` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `6455957a49fbc0e74363c00d8fcb117ab62c2fc149ffa16891fb98b096de4921` (пересобран; код EBOOT в шаге не менялся) |
| `gbadhoc_me.prx` | 164 642 B, SHA256 `e23a761b5d7858870f5a96e1e4a8830f17f2d4c56df38929112a6499454f5ec3` (+1 440 B; `me_fast_bitmap` 1 332 B) |
| `gpsp_adhoc.elf` | 7 607 560 B, md5 `ed98da11a588780d7bc5c60de611e89f` |
| `layout.lock` | `release:ok`, без `--spend-page`, 77 записей, 0 отличий (пины не двигались) |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.2 — маска отказа mfb_why в perf_log.csv

### Зачем

Замер на PSP Street (DRIV3R, 222 МГц, езда, `mode=4`): `me_busy_us`
19.0–20.3 мс, как до Шага 3.1, то есть `mfb_draw()` отклоняет кадры езды.
Вместо догадок каждый отказ теперь несёт причину.

### mfb_why

`mfb_draw()` получил необязательный `uint32_t *why`: OR всех сработавших
проверок (0 = кадр нарисован быстрым путём).

| бит | значение |
|---|---|
| `0x001` | `log_n != 0` или `ME_LOGF_OVERFLOW` |
| `0x002` | режим не 3/4/5 |
| `0x004` | BG2 выключен или `DISPCNT` меняется между строками |
| `0x008` | OBJ включён |
| `0x010` | окна WIN0/WIN1/OBJWIN |
| `0x020` | Forced Blank |
| `0x040` | `BLDCNT != 0` |
| `0x080` | mosaic на BG2 |
| `0x100` | неединичная аффинная матрица или сдвиг (`affine_seed` / `affine_line`) |

Проверки больше не выходят на первой неудаче: маска копится по всем 160
строкам, поэтому одна строка лога говорит всё, что не так с кадром.

### Доставка на хост

- `me_mbox` (me_mbox.h): в конец добавлено `volatile unsigned int mfb_why`
  (как `bright_*`); `ME_MBOX_VERSION = 3` не менялся, `me_render_desc` не
  менялся (static_assert `<= 128 B` в glue держит).
- `me_render_glue.cc`: после быстрого пути или replay `mb->mfb_why = why`.
- `me_host.h/.c`: `me_host_mfb_why()` читает последнее значение (`~0u`,
  пока ME не поднят).
- `perf_log.csv` (Шаг 3.0): в конец строки добавлена колонка `mfb_why`
  (`0x%x`), заголовок обновлён холодным писателем `perf_log_write()`:
  `t_s,mhz,smooth,emu_fps,drw_fps,core_us,me_wait_us,me_busy_us,gu_us,smc,dma,gba_mode,bld_mode,mfb_why`

### Тест

`tools/test_me_fast_bitmap.c`: при каждом отказе сверяется ТОЧНАЯ маска
(`0x01` log/overflow, `0x06` mode, `0x04` page/BG2, `0x0c` OBJ, `0x14` WIN,
`0x24` blank, `0x40` BLDCNT, `0x80` mosaic, `0x100` affine/seed/line), при
успешном кадре — 0. У мутаций `DISPCNT` на одной строке бит `0x004`
выставляется вместе с причиной: `DISPCNT` действительно разный по строкам.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_me_fast_bitmap` с масками), `ctl_map`, `sleep_power`, `ff`, `fe_readme` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `099db0b4b904e9c08902d3277fd092a133bd87462189dbba179521d2461598ef` |
| `gbadhoc_me.prx` | 164 738 B, SHA256 `6d5ef87bef0f1738544d1172eef03333f408feee740f0286fdb92f33de8c26f5` (`me_fast_bitmap` 1 408 B, `me_render_run` 2 152 B) |
| `gpsp_adhoc.elf` | 7 607 892 B, md5 `99ec15762f78812d43c4bbc6104a5dcf` |
| `layout.lock` | `release:ok`, без `--spend-page`; `write` перезаписал анкер `pace_frame` 0x0878→0x08f4; пины не двигались |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.3 — универсальное ускорение video.cc на Media Engine (-Os + быстрые циклы)

### Зачем

Замер `perf_log.csv` на PSP Street (222 МГц): DRIV3R (`mode=4`, `why=0x49` =
mid-frame log + OBJ + BLDCNT) и Metroid Fusion (Mode 0 + Alpha) оба идут через
`video.cc` на ME — 122 КБ шаблонного кода против 16 КБ I-cache. Быстрый
bitmap-путь Шагов 3.1/3.2 такие кадры не берёт по замыслу (OBJ/эффекты),
поэтому ускоряется сам рендерер. Все правки в `video.cc` — под
`#ifdef ME_PRX_BUILD`, EBOOT не меняется.

### video.o под 16 КБ I-cache

- `psp/me/Makefile`: только `video.o` собирается `-Os`
  (`VIDEO_CXXFLAGS = $(filter-out -O2,$(CXXFLAGS)) -Os`); `me_render_glue.o`
  (где живёт `scale2x_sharp`) остаётся `-O2`.
- `psp-size` секции `.text`: **130 450 B** было (`-O2`, до шага) → **107 518 B**
  стало (`-Os` с новым кодом); тот же новый исходник при `-O2` — 132 354 B,
  то есть `-Os` экономит 24 836 B (−18.8 %). PRX целиком: 164 738 → 141 882 B.

### render_scanline_bitmap (`ME_PRX_BUILD`)

- В BLIT-плече для `mode == 4` (`!mosaic`): чтение выровненного `u32 p4`
  (4 индекса), невыровненный вход и хвост — одиночными пикселями. Нулевой
  индекс по-прежнему ничего не пишет для ВСЕХ mode-4 режимов (у helper'а это
  `else if (val)` вокруг всей ветки): FULLCOLOR/INDXCOLOR пишут
  `pal[idx]` / `idx | px_attr`, STCKCOLOR — `idx | px_attr | (old << 16)`.
- Для Mode 3/5 DIRECT (`!mosaic`) пара пикселей за одно 16-битное чтение.

### merge_blend (`ME_PRX_BUILD`)

- Указатели вместо индексов; `pal`, `pa`, `bf_inv` вынесены из цикла.
- Пара пикселей: если оба не могут вызвать эффект (`mb_no_effect` повторяет
  ровно guard'ы цикла), пишется один 32-битный store
  `pal[p0 & 0x1FF] | (pal[p1 & 0x1FF] << 16)`.
- `BLEND_ONLY`: если оба пикселя блендятся, два результата тоже уходят одним
  store. Общий однопиксельный путь принимает те же решения, что и раньше.

### Тест

- В `video.cc` размечены `@extract`-регионы `me:vdtypes` / `me:bitmap` /
  `me:merge`; `tools/tests/test_me_video_fast.py` извлекает их и компилирует
  `tools/test_me_video_fast.cc`: одна и та же текстовая функция дважды —
  общая ветка и ME-ветка — в двух namespace, обе гоняются на одних входах и
  сравниваются побитово (все `rdtype` × Mode 3/4/5, все `bldtype` ×
  `st_objs` × `can_saturate`, разные выравнивания `start`/`end`, под
  ASan/UBSan).
- Этот A/B сразу поймал ошибку: INDXCOLOR в Mode 4 тоже не пишет нулевые
  индексы (исправлено до коммита).

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_me_fast_bitmap`, новый `test_me_video_fast`), `ctl_map`, `sleep_power`, `ff`, `fe_readme` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `video.o` `.text` | 130 450 B (-O2, до) → 107 518 B (-Os, после); PRX −22 856 B |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `099db0b4b904e9c08902d3277fd092a133bd87462189dbba179521d2461598ef` — побайтово как в Шаге 3.2 |
| `gbadhoc_me.prx` | 141 882 B, SHA256 `0af903fdc709aec8f0877c6be865f579b6eee4977e86be82bfb6f4e515f3767a` |
| `gpsp_adhoc.elf` | 7 607 892 B, md5 `99ec15762f78812d43c4bbc6104a5dcf` (не менялся) |
| `layout.lock` | `release:ok`, без `--spend-page`, 77 записей, 0 отличий |
| PSP-1000 boot heap | 11 122 076 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.3b — размещение perf-хелперов (ci_greps R6)

`ci_greps` R6 требует, чтобы статичная функция, которую зовёт только
`main()`/`frame_loop`, несла `noinline` + `section()` либо `always_inline`.
Два хелпера Шага 3.0 были без этого (R6 красный уже на HEAD, не из-за 3.3):

- `perf_core_add` → `static inline __attribute__((always_inline))`;
- `perf_window_tick` → `noinline, section(".text.fe_cold2.perfwin")`
  (тик раз в итерацию, код ушёл в холодный хвост).

`layout_lock.py write` переписал анкер `pace_frame` 0x08f4 → 0x0548; пины не
двигались, `--spend-page` не использовался. R6: 0 новых нарушений, T11 green.
Release после правки: `EBOOT.PBP` SHA256
`f6ba59ee077514e2b976a3179794d075e9c97eb6711adc09188f73c80988a51d`,
`gpsp_adhoc.elf` md5 `f44795a73280023e66f764b441005fcd`; `gbadhoc_me.prx`
тот же (`0af903fd…`), 0 предупреждений.

## Шаг 3.4 — аппаратный GBA PPU на GE (Mode 4 + mid-frame палитра + OBJ) и ME_SCALE2X_FROM_OUT

Этот шаг меняет и `EBOOT.PBP`, и `gbadhoc_me.prx`.

### Зачем

DRIV3R (`mode=4`, `why=0x49` = mid-frame log + OBJ + BLDCNT) идёт через
`video.cc` на ME: 11.5–12.5 мс на 333 МГц (19.0 на 222) за 256-цветный
битмап, который GE рисует одной текстурой. Теперь кадр Mode 4 рисует GPU
PSP, а ME при `scale2x sharp` получает только 2x-ядро поверх готового
1x-буфера.

### ME_SCALE2X_FROM_OUT (me_mbox.h, me_render_glue.cc)

- `ME_SCALE2X_FROM_OUT 0x80u` OR-ится в существующее `scale2x_en`
  (`0x81` = sharp + from-out); `me_render_desc` не менялся (68 B).
- `me_render_run()` в этом режиме: сразу `input_seq = seq` (живые массивы
  ядра не читаются, ожидания хоста нет), `me_inv` для `d->out`
  (`out_pitch * 160 * 2`), только 2x-ядро (`me_run_scale2x_sharp` теперь
  принимает и pitch источника), `sync`, `mfb_why = 0` и контрольная
  сумма 1x-слов (та же, что считает обычная запись `d->out`, чтобы
  redraw-валидация цвета работала). Обычный путь маскирует бит
  (`en & ~ME_SCALE2X_FROM_OUT`).

### ge_ppu.h (новый, header-only, чистый C)

План кадра без единого PSP-вызова, поэтому host-тест проверяет весь разбор:

- `ge_ppu_check_mode4()` возвращает `GE_WHY_*`-маску (0 = GE нарисует):
  - все 160 строк: Mode 4, BG2 вкл., forced blank/окна выкл., одинаковые
    page/OBJ/1D-2D-биты; mosaic BG2 = 0; identity affine (PA/PD 0x100,
    PB/PC 0, seed X/Y 0, `affine_line` = `(0, y << 8)`);
  - `BLDCNT`: mode 0 на всех строках; ST-OBJ поддержан, когда 2nd target
    содержит BG2 (bit 11) или backdrop (bit 8), и BLDCNT/BLDALPHA не
    меняются по строкам;
  - mid-frame log: overflow — отказ; `ME_LOG_PAL` поддержан полосами;
    `ME_LOG_VRAM` в видимую страницу Mode 4 (`0x0000..0x95FF` или
    `0xA000..0x135FF`) или в OBJ VRAM (`0x10000..0x17FFF`, при OBJ) —
    отказ, в скрытую страницу — игнорируется; `ME_LOG_OAM/OAMREP` при
    OBJ — отказ;
  - OBJ: выключенные, запрещённые (shape 3, mode 3), невидимые и тайлы
    < 512 в bitmap-режиме пропускаются; видимые affine / OBJ-window /
    mosaic дают `GE_WHY_OBJ`; поддержаны mode 0 и ST-OBJ, 4/8 bpp, все
    размеры, H/V flip, 1D/2D, X 9-bit и Y 8-bit wrap, приоритет к BG2.
- Полосы палитры: как `video_me_log.h` — палитра строки 160 откатывается по
  `old_v` в обратном порядке до строки 0, затем `new_v` применяется по
  границам; `bands.y0[]/k0[]` называют начала полос и курсоры лога,
  `pal0[]` — палитра, которой рисуется строка 0.
- `ge_ppu_decode_objs()` раскладывает видимые спрайты в T8 scratch с
  ремапом 4bpp (`bank * 16 + p`, 0 остаётся прозрачным), чтобы одна
  256-цветная OBJ-CLUT обслуживала 4 и 8 bpp. Адресация тайлов повторяет
  `render_sprite` (номер тайла в 32-байтных единицах, 1D-строка
  `(w/8) * tile_bsize`, 2D-строка 1024 B, wrap OBJ VRAM 32 KiB).

Биты `GE_WHY_*`: `LOG 0x0001`, `MODE 0x0002`, `BG2 0x0004`,
`WIN 0x0008`, `BLANK 0x0010`, `MOSAIC 0x0020`, `AFFINE 0x0040`,
`BLD 0x0080`, `VRAMLOG 0x0100`, `OAMLOG 0x0200`, `OBJ 0x0400`.

### GE-рендерер (video_psp.c/.h, `.text.fe_cold2.geppu`)

- Ленивый VRAM target `g_ge_ppu_tex`, 256 x 160 x 2 = 81,920 B,
  8 KiB-выровненный сразу после sharp; сохранение и захват экрана
  сдвинуты за него (всего 2,055,168 из 2,097,152 B). `vram_at()` решает.
- CLUT `GU_PSM_8888` (1 KiB, 16 B aligned, writeback) из
  `palette_ram_converted` с presentation colour (`vcol_conv`,
  `video_color_mode`/`gba_cc_lut`), alpha 0 у индекса 0.
- BG: T8, адрес `vram + page`, `tbw = 240`, texw 256, texh 256,
  `GU_NEAREST`, `GU_ALPHA_TEST(GU_NOTEQUAL, 0, 0xFF)`; перед чтением
  `sceKernelDcacheWritebackRange` видимой страницы (38,400 B).
- На каждую полосу: backdrop, задние спрайты (`obj_prio > bg2_prio`,
  приоритеты 3..bg2+1, OAM 127→0), битмап, передние спрайты
  (`<= bg2_prio`, bg2..0, OAM 127→0). ST-OBJ идут `GU_BLEND` с
  `GU_FIX/GU_FIX` из BLDALPHA.
- Список GU ограничен по словам: при переполнении он завершается и
  синхронизируется, открывается следующий (состояние GU сохраняется,
  target/scissor переиздаются).
- Восстановление: alpha test/blend выкл., scissor 480x272, region
  экрана, `VID_GU_TARGET()`.
- Вывод: с `dst_1x` — `sceGuCopyImage` 240x160 VRAM→RAM (GE DMA) и
  `sync`, затем хост шлёт ME команду `SHARP | FROM_OUT`; без него —
  `vid_draw_prestaged(g_ge_ppu_tex, 240, 160)` (0 мс ME).

### Интеграция (merend.d) и perf_log.csv

- На видимом vcount-160 посте (GBA, без rewind) сначала пробуется GE.
  Успех: `g_mer_full_copy = 1` (зеркало VRAM у ME не кормилось), при
  2x-режиме пост в ME только 2x-ядра (с `me_vram_map_consumed()` после
  input-хендшейка), иначе `g_mer_ready/pending/last_presented = -1` и кадр
  уже нарисован. Любой отказ идёт прежним путём ME.
- `perf_log.csv`: последняя колонка `mfb_why` заменена на `ge_why`
  (`0x0` = кадр нарисован GE, иначе `GE_WHY_*`-маска, `0xffffffff` = не
  пробовали).

### Тесты

- `tools/test_ge_ppu.c` (набор `video_buffers`): чистый Mode 4, Mode 4 +
  OBJ (размер, bank, приоритет, flip, wrap X/Y), полосы `ME_LOG_PAL`
  (палитра строки 0 из `old_v`, курсоры, replay по полосам), игнор
  `ME_LOG_VRAM` в скрытую страницу и отказ в видимую (page 0/1, OBJ),
  OAM-лог при OBJ, overflow, отказы WIN/blank/BG2/mode/page/mosaic/
  BLDCNT/affine/seed/line, affine OBJ/OBJ-window/mosaic/ST-OBJ,
  per-line BLDALPHA, декодирование 4 и 8 bpp.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. новый `test_ge_ppu`), `ctl_map`, `sleep_power`, `ff`, `fe_readme`, `ci_greps R6` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `8fbcd4d7bf4bd14164428bc4763553f59b1f2ea29aee0dde893740bc75238901` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` |
| `gpsp_adhoc.elf` | 7 640 176 B, md5 `bbc645e8d3bbd413ee3de1309c98c307` |
| `layout.lock` | `release:ok`, 77 записей, 0 отличий, без `--spend-page`; `pin ro` `--move` 0x08add05c → 0x08ade000 (+4 004 B, gap 636 B), анкеры `pace_frame` 0x0548→0x074c и `netpacket_iface` 0x0030→0x0fc8 перезаписаны `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 081 116 B (было 11 122 076; −40 960 = 32 KiB scratch + план/CLUT + код) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.4b — хотфикс GE PPU: alpha func, CLUT в display list, 6-битный зелёный

Только `gpsp/psp/video_psp.c` (+DEVLOG); `ge_ppu.h` и ME PRX не менялись.

- `ge_ppu_target_begin()` явно ставит `sceGuAlphaFunc(GU_NOTEQUAL, 0, 0xFF)`
  (при включённом `GU_ALPHA_TEST` без этого сравнение оставалось
  дефолтным), а `GE_CMD_REGION2` теперь инклюзивный:
  `((160 - 1) << 10) | (240 - 1)`, как в `ge_ppu_target_end()`.
- Статический `g_ge_clut[256]` удалён: `ge_ppu_clut()` берёт 1 KiB из
  текущего display list (`sceGuGetMemory(256 * 4 + 16)`), выравнивает на
  16 B, заполняет, пишет D-cache и грузит в GE. Статический буфер мог быть
  перетёрт, пока GE ещё читал его из поставленного в очередь списка.
  Все `ge_ppu_room()` перед CLUT резервируют >= 300 слов (260 на CLUT).
- `ge_ppu_abgr()`: для `USE_PSP_RGB565_FORMAT` и обычного RGB565 зелёный
  распаковывается как 6-битный (`(c >> 5) & 0x3F`, расширение
  `(g << 2) | (g >> 4)`); `USE_XBGR1555_FORMAT` остаётся 5-битным.
- `vid_ge_ppu_render_mode4()` отказывает (`GE_WHY_LOG`), если
  `vram + page` не выровнен на 16 B: GE никогда не сдвинет текстуру молча.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers`, `ctl_map`, `sleep_power`, `ff`, `fe_readme`, `ci_greps R6` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `a0ac91a54a44ac00960796ec26f4d69b96aec51019bbd9a8313c23025b651c71` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` (не менялся) |
| `gpsp_adhoc.elf` | md5 `349f5fe74f21ba953c9f01bec7c9c34f` |
| `layout.lock` | `release:ok`, 77 записей, 0 отличий, без `--spend-page`, пины не двигались (`ro` gap 572 B) |
| PSP-1000 boot heap | 11 081 116 B |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.4c — GE PPU: аффинные OBJ, OBJ mosaic=0, scratch 256x256

Замер PSP Street (DRIV3R, 222 МГц, scale2x sharp): на кадрах с `ge_why = 0x0`
GE PPU + `ME_SCALE2X_FROM_OUT` дали 61 FPS (`me_busy_us` 19.5 → 8.48 мс,
`me_wait_us` 94 мкс); на езде по городу срабатывал единственный бит
`GE_WHY_OBJ`. Изменены только `gpsp/psp/ge_ppu.h`, `gpsp/psp/video_psp.c` и
`gpsp/tools/test_ge_ppu.c`; ME PRX не менялся.

### Диагностические биты (ge_ppu.h)

- `GE_WHY_OBJ 0x0400` — OBJ window или активный OBJ mosaic;
- `GE_WHY_OBJ_SCRATCH 0x0800` — не хватило места в T8 scratch;
- `GE_WHY_OBJ_DISPCNT 0x1000` — смена OBJ enable или 1D/2D mapping
  mid-frame (раньше это был общий `GE_WHY_OBJ`).

### OBJ mosaic

- `GE_REG_MOSAIC 0x26`; `obj_mosaic_active` = 1, если хотя бы на одной из
  160 строк `(MOSAIC & 0xFF00) != 0`. Спрайт с битом mosaic отказывает
  (`GE_WHY_OBJ`) только при активном размере — как `video.cc` (1922),
  который игнорирует `REG_MOSAIC == 0`.

### Аффинные OBJ

- `ge_ppu_obj` получил `affine` (0 обычный, 1 аффинный, 2 double-size) и
  `aff_param`. `attr0 & 0x0100` больше не отказ: бит `0x0200` у аффинного
  спрайта — double-size (disable остался только
  `(a0 & 0x0300) == 0x0200`), видимость считается по `scr_w/scr_h`
  (`2 * w/h` у double), `flip = 0`.
- `ge_ppu_obj_rect()` учитывает double-size.
- `ge_ppu_decode_objs()` принимает `oam` и `int *out_used_h`; для аффинных
  спрайтов источник каждого экранного пикселя считается ровно как в
  `render_affine_object()` (центр спрайта — точка отсчёта, матрица из
  param set `p`: `oam[p*16+3/7/11/15]` = dx/dmx/dy/dmy, 8.8 fixed point),
  пиксели вне исходного `w x h` пишутся нулём (прозрачны). `out_used_h`
  отдаёт фактически занятую высоту shelf-упаковки (0 без спрайтов).

### Scratch и writeback (video_psp.c)

- `GE_PPU_SCR_H` 128 → 256 (256x256 = 64 KiB).
- Ошибка упаковки ставит `GE_WHY_OBJ_SCRATCH`; writeback только занятых
  строк: `used_h * GE_PPU_SCR_W`.

### Тесты

`tools/test_ge_ppu.c`: аффинный спрайт 90° (центр, +x→−y, −x→+y), double-size
(центр 8,8, угол прозрачен), масштаб 2x по X и Y, `used_h`; OBJ mosaic при
`REG_MOSAIC == 0` принят и при ненулевом размере отклонён; `GE_WHY_OBJ_SCRATCH`
(спрайт 8x8 в 4 строки scratch не влезает); `GE_WHY_OBJ_DISPCNT` для смены
OBJ enable и 1D/2D; прежние случаи (Mode 4, палитровые полосы, страницы VRAM,
OAM-лог, overflow, WIN/blank/BG2/mode/mosaic/BLDCNT/affine, ST-OBJ,
4/8 bpp decode) сохранены.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers`, `ctl_map`, `sleep_power`, `ff`, `fe_readme`, `ci_greps R6` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `595af5ad020be1524bf2fa3dd8fabdc9b89a7866fdee83b4f66f2d0d33708f52` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` (не менялся) |
| `gpsp_adhoc.elf` | md5 `c64991f02d49de885b43f29928f7bf65` |
| `layout.lock` | `release:ok`, 77 записей, 0 отличий, без `--spend-page`; `pin ro` `--move` 0x08ade000 → 0x08ade184 (+388 B, gap 0), `netpacket_iface` 0x0fc8 → 0x1188 через `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 048 348 B (было 11 081 116; −32 768 = scratch 32 → 64 KiB) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.4d — GE PPU без CPU-накладных: инкрементальный CLUT, одно-проходные OBJ, быстрый декод

Замер PSP Street (DRIV3R, 222 МГц): `ge_why = 0x0` на 100 % кадров езды
(ME в sharp bilinear = 0 мкс, в scale2x sharp ~10.3 мс, `me_wait` ~0.1 мс),
но `core_us` вырос с 12.2 до 19–20.5 мс: подготовка в
`vid_ge_ppu_render_mode4()` тратила ~7–8 мс на пересчёт 256 цветов CLUT и
двойной проход OBJ на каждой полосе палитры, попиксельный декод обычных
спрайтов и лишний writeback VRAM в `me_rend_fill_desc()`.

### Инкрементальный CLUT (video_psp.c)

- 16-битная палитра больше не пересобирается в ABGR на каждой полосе:
  один раз конвертируются `bg_abgr[256]` (индекс 0 — alpha 0, остальные
  0xFF), `bg0_abgr` (backdrop, alpha 0xFF) и, при спрайтах,
  `obj_abgr[256]`.
- `ge_ppu_apply_abgr()` проходит только записи лога `log[k .. k0[b]]`:
  `idx < 256` правит `bg_abgr[idx]` (и `bg0_abgr` при `idx == 0`),
  `idx >= 256` при наличии спрайтов правит `obj_abgr[idx - 256]`;
  возвращает число изменённых BG-записей.
- `ge_ppu_clut_upload(abgr)` берёт 1 KiB из display list
  (`sceGuGetMemory(1024 + 16)`), выравнивает на 16 B, копирует, пишет
  D-cache и грузит в GE.

### Быстрый проход слоёв при `!obj_pal_varies`

- Backdrop: один прямоугольник 0..240 x 0..160, когда `pal0_moves == 0`
  (новое поле плана); иначе полосами ДО спрайтов (backdrop под ними),
  после чего `bg_abgr`/`bg0_abgr` восстанавливаются.
- Задние спрайты: один `ge_ppu_obj_pass(0, 0, 160, obj_abgr, ...)`.
- Битмап: текстура выставляется один раз, затем по полосам —
  инкрементальное обновление, `ge_ppu_room`, upload и квад; полосы без
  BG-изменений сливаются с соседней.
- Передние спрайты: один `ge_ppu_obj_pass(1, 0, 160, obj_abgr, ...)`.
- При `obj_pal_varies` сохранён по-полосный порядок (backdrop → задние
  OBJ → битмап → передние OBJ), но тоже на инкрементальных CLUT.
- Порог `ge_ppu_room()` поднят с 6000 до 7200 слов (из 8192): запас на
  завершение списка и финальный present/CopyImage.

### Быстрый декод обычных спрайтов (ge_ppu.h)

`ge_ppu_decode_objs()` для `!o->affine` больше не зовёт
`ge_ppu_obj_index()` на каждый пиксель: `base_off`, `tile_bsize` и
`row_pitch` считаются раз на спрайт, байтовое смещение тайл-строки — раз
на строку (с vflip), дальше пиксели идут прямым обходом байтов VRAM
(4 bpp с `bank * 16`, hflip и маской `0x7FFF`). `test_ge_ppu.c` сверяет
результат с `ge_ppu_obj_index()` на 64 случайных спрайтах (все формы,
размеры, 4/8 bpp, 1D/2D, флипы, банки, в т.ч. за экраном).

### merend.d

- `me_rend_fill_desc(out, ge_from_out)`: при `ge_from_out == 1` не пишет
  назад живые VRAM/OAM/палитру, лог и capture — ME в
  `ME_SCALE2X_FROM_OUT` читает только `d->out` (уже в RAM после копии GE)
  и сам `d`.
- Время `vid_ge_ppu_render_mode4()` меряется `sceKernelGetSystemTimeLow()`
  и при успехе прибавляется в `perf_gu_add()`, поэтому `gu_us` в
  `perf_log.csv` показывает и работу GE PPU.

ME PRX не менялся.

### Результаты

| Что | Значение |
|---|---|
| `video_buffers` (вкл. `test_ge_ppu`), `ctl_map`, `sleep_power`, `ff`, `fe_readme`, `ci_greps R6` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `6f9cd95412dc90610394be16f92cddc2dea9e3c37f47fe5a3ce9c1036196e83f` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` (не менялся) |
| `gpsp_adhoc.elf` | md5 `de26a481791a3d3b3d4df9ec892ebf90` |
| `layout.lock` | `release:ok`, 77 записей, 0 отличий, без `--spend-page`; `pin ro --move` 0x08ade184 → 0x08ade384 (+512 B, gap 0), `pace_frame` 0x074c→0x07a8 и `netpacket_iface` 0x1188→0x1388 через `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 048 348 B (не менялся) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.4e — временная разбивка GE PPU в perf_log.csv

Замер PSP Street (DRIV3R, 222 МГц) после 3.4d: `vid_ge_ppu_render_mode4()`
всё ещё тратит ~7.1 мс в sharp bilinear и ~10.9 мс в scale2x sharp при
`ge_why = 0x0`. Чтобы точно знать, какая фаза это съедает, добавлен
временный микро-профайлер. `ge_ppu.h` и ME PRX не менялись.

### vid_ge_ppu_prof (video_psp.h/.c)

- Структура: `chk_us` (ge_ppu_check_mode4), `dec_us` (ge_ppu_decode_objs),
  `bld_us` (display list + CLUT + полосы до CopyImage/present), `end_us`
  (CopyImage/present + финальный flush), `bands`, `nobj`, `aff_n`
  (видимые аффинные спрайты), `syncs` (перезапуски списка в
  `ge_ppu_room()`), `obj_pv` (`obj_pal_varies`).
- `vid_ge_ppu_render_mode4()` замеряет четыре фазы
  `sceKernelGetSystemTimeLow()`, сбрасывает `g_ge_ppu_syncs` перед списком
  и сохраняет всё в `static vid_ge_ppu_prof g_ge_ppu_prof` только для
  принятого кадра (rc == 1).
- `vid_ge_ppu_get_prof(vid_ge_ppu_prof *out)` — холодная (`noinline`,
  `.text.fe_cold2.geppu`), поэтому горячие пины и R6 не трогаются.

### perf_log.csv (loop.inc.c, pacing.a.inc.c)

- `perf_log_write()` получил `const vid_ge_ppu_prof *gp`; в конец заголовка
  и каждой строки дописаны колонки
  `ge_chk,ge_dec,ge_bld,ge_end,ge_bands,ge_nobj,ge_aff,ge_syncs,ge_opv`.
- Чтение `vid_ge_ppu_get_prof()` и обнуление при `g_mer_ge_why != 0` (GE не
  рисовал кадр) живут в холодном `perf_window_tick()`
  (`.text.fe_cold2.perfwin`).

### Результаты

| Что | Значение |
|---|---|
| `video_buffers`, `ctl_map`, `sleep_power`, `ff`, `fe_readme`, `ci_greps R6` (Docker `gcc:13`) | все PASS, 0 FAIL |
| `EBOOT.PBP` | 3 416 061 B, SHA256 `02ee1671ff22b341a50937491d6ae9403a965b9a2f80d99b77364830d521c6b1` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` (не менялся) |
| `gpsp_adhoc.elf` | md5 `9ae29d2f385cabdcb688e5acb7cd5276` |
| `layout.lock` | `release:ok`, 77 записей, 0 отличий, без `--spend-page`; `pin ro --move` 0x08ade384 → 0x08ade720 (+924 B, gap 0), `netpacket_iface` 0x1388 → 0x1708 через `write`; аппаратный A/B перемещения — за рамками задачи |
| PSP-1000 boot heap | 11 048 348 B (не менялся) |
| `psp-fixup-imports` / предупреждения компилятора | чисто / 0 |

## Шаг 3.4f — декодирование OBJ по строкам тайлов и диагностика GE → ME

На PSP Street в DRIV3R при 222 МГц исходное `ge_dec` составляло около 5 мс
при 53–65 OBJ, из них два аффинных. Цель на той же сцене — менее 0,5 мс.
Проекция на GE убирает с CPU выборку аффинных пикселей. Ожидаемый выигрыш
зависит от размеров и обрезки OBJ. Для обычных OBJ индексы должны совпадать
с эталонной выборкой попиксельно.

- GE рисует аффинный OBJ полосой из двух треугольников с обратной матрицей
  из OAM и ближайшей выборкой. Clipping ограничивает отрисовку прямоугольником
  OBJ и текущей полосой палитры. Double-size декодирует только базовый
  прямоугольник, вчетверо меньше полного экранного прямоугольника.
- Обычные и аффинные OBJ используют общий декодер строк тайлов. В 4 bpp
  одно 32-битное чтение даёт восемь индексов через таблицу банка. 8 bpp
  копирует строку двумя словами или читает её в обратном порядке при H-flip.
- Первый полный ME render после кадров GE получает `oam_updated`, чтобы
  пересобрать список приоритетов OBJ. Проверка ветвей Mode 4 BLIT и ST-OBJ
  merge в `video.cc` не выявила отдельного дефекта, объясняющего бирюзовое
  небо.
- В свежем `perf_log.csv` колонка `ge_bldc` содержит hex
  `(line << 16) | BLDCNT` первой строки с отказом по `GE_WHY_BLD`.
  Код сохраняется на кадрах с откатом на ME. При замере нужен новый CSV,
  чтобы заголовок включал колонку.

Чистый release коммита `4d99e86` собран на закреплённом `pspdev/pspdev`. `layout.lock` — `release:ok`,
77 записей, 0 отличий. GE PPU находится в `.text.fe_cold2.geppu`. Две функции
CSV занимают свободное место перед пином `fe_head`. Запас перед `ro` — 112 B,
heap при запуске на PSP-1000 — 11 048 348 B. Импорты обработаны чисто.
Компиляция C/C++ прошла без предупреждений. Ассемблер повторил 10
предупреждений родительского коммита о нулевом размере `.space`
в `mips_stub.S`.

| Артефакт | Значение |
|---|---|
| `EBOOT.PBP` | 3 416 061 B, SHA256 `7ed2de87ca535d019ab4be8b698f8dc3ec2bcf76855b6023bc9ceb35eb7f9ac3` |
| `gpsp_adhoc.elf` | MD5 `8d742b4fab6072ae5e8ec17394b80ba3` |
| `gbadhoc_me.prx` | 142 274 B, SHA256 `14b4a224e60526468338966c6c4f0ec6fe3dd70f184d6043514cfcb2057df2ac` |

В Docker `gcc:13` прошли `video_buffers`, `ctl_map`, `sleep_power`, `ff`,
`fe_readme` и `ci_greps R6`. Тест GE PPU также прошёл с ASan и UBSan.
Полный прогон дал 59 PASS, 3 FAIL и 1 SKIP. На родительском коммите также
падают `fe_favs` и `harness_keys`. Для `gb` и `rom_load` недоступны
эталонные коммиты.
Сравнение flavours заблокировано сборкой Lab: родительский коммит и 3.4f
останавливаются при линковке на `row_bscan_b` и следующих пинах.

Аппаратный замер `ge_dec` и повтор сцены заднего хода DRIV3R остаются
открытыми.

## Шаг 3.4g — маска BLDCNT и ускорение GE PPU

- Для полупрозрачных OBJ разрешены BG2 (`0x0400`), фон (`0x2000`) или оба
  (`0x2400`) как вторая цель смешивания. В сцене заднего хода DRIV3R это
  устраняет отказ `ge_why=0x80` при `BLDCNT=0x2400`. Тест проверяет все
  три разрешённые маски и отказ с диагностикой для BG0|BG3 (`0x0900`).
- Декодер выбирает цикл по глубине и H-flip один раз на OBJ, сохраняет
  таблицу последнего банка 4 bpp и пишет полную строку 4 bpp двумя словами.
  Подготовка строк общая для всех четырёх циклов. Обрезанная строка проходит
  через выровненный буфер и копирует в атлас только видимые пиксели.
  Эталонная попиксельная проверка охватывает обе глубины, отражения,
  обрезку, обе схемы адресации и переход через границу OBJ VRAM.
- Кэш ABGR хранит палитру строки 0 с ключом из режима цвета и указателя
  LUT. При совпадении ключа конвертируются только изменившиеся записи.
  Записи журнала палитры применяются к рабочим копиям CLUT.
- Цель на PSP при 222 МГц и `scale2x sharp` — `ge_dec` менее 1 мс,
  `ge_bld` около 0,35 мс и выигрыш 1–1,5 мс за кадр. Аппаратный замер
  и повтор сцены заднего хода остаются открытыми.

В Docker `gcc:13` прошли `video_buffers` (включая `test_ge_ppu`),
`ctl_map`, `sleep_power`, `ff`, `fe_readme` и `ci_greps R6`.
Первый запуск `ctl_map` начал штатный прогон с санитайзерами и был
остановлен. Повтор и остальные проверки прошли без санитайзеров.

Первые две release-сборки на закреплённом образе остановились при линковке на
пине `ro`. После уплотнения `.text.fe_cold2.geppu` в объекте
`video_psp.o` уменьшилась с 8 796 до 8 468 B. В объекте родительской
сборки секция занимала 7 928 B.

Пин `ro` перенесён через `layout_lock.py regen release --move` с
`0x08ade720` на `0x08ade8b0` (+400 B, gap 0). `layout_lock.py write`
обновил анкер `netpacket_iface` с `0x1708` до `0x1888`. Аппаратный
A/B для нового размещения остаётся открытым.

Чистая release-сборка на закреплённом образе прошла с `layout.lock
release:ok` (77 записей, 0 отличий, `ro=0`, без `--spend-page`).
`psp-fixup-imports` прошёл чисто. Компиляторы C/C++ выдали 0
предупреждений. Ассемблер повторил 10 предупреждений о нулевой `.space`
в `mips_stub.S`. Heap при запуске — 11 040 156 B на PSP-1000 и
39 351 708 B на PSP Go.

| Артефакт | Размер, B | Хеш |
|---|---:|---|
| `EBOOT.PBP` | 3 416 061 | SHA256 `993a63419782ab12d4266eb605e81698b62fe024cc1c73a1327ce154985a111b` |
| `gpsp_adhoc.elf` | 7 646 984 | MD5 `9efb6e057f939c9f32fee6866754e167` |

## Шаг 3.5 — вывод scale2x sharp во время GBA VBlank

В замере 3.4g на PSP Street при 222 МГц DRIV3R шла с 49,0 FPS в
`scale2x sharp`. Около 3,6 мс кадра занимало ожидание GE при смене буфера.
Участок эмуляции GBA VBlank даёт 3,5–4,5 мс для перекрытия этой работы.

- При выходе из видимой области GE начинает вывод готового кадра из
  предыдущего буфера ME. OSD рисуется после `retro_run()`. При задержке
  ME или активном HUD перемотки действует прежний путь вывода.
  Проверка HUD использует `g_rw_on || g_rwh.denied` из кода перемотки.
- GE копирует видимую область 2× из основной памяти в eDRAM вместе с
  защитной строкой и столбцом. Чёрные поля рисуются отдельно. Сохраняются
  режимы фильтрации и LCD-сетка.
- Убрана покадровая очистка 80 КиБ D-кэша перед GE DMA в 1× буфер.
  CPU записывает свои изменения обратно при инициализации и при
  восстановлении 1×. Чтения CPU используют инвалидацию или uncached
  alias, а ME инвалидирует вход перед 2× масштабированием.

В Docker `gcc:13` прошли `test_ge_ppu`, `run_ff_tests.py` (12 из 12
мутантов обнаружены), `test_lowlat_policy.py` и `ci_greps R6`.
Санитайзеры не включались. В FF-стенде остались три существующих
предупреждения о типах указателей. Аппаратный замер времени кадра
остаётся открытым.

Первая линковка после добавления проверки HUD остановилась на пине
`ro`. По карте линковки `layout_lock.py regen release --move` перенёс
`ro` с `0x08ade8b0` на `0x08adeb30` (+640 B, gap 0, без
`--spend-page`). В ELF повторной сборки `netpacket_iface` сместился
с `0x1888` на `0x1b08`, а `pace_frame` с `0x07a8` на `0x07b0`
при прежнем размере функции. Оба адреса записаны через
`layout_lock.py write`. Проверки продолжены на готовом ELF.

Чистый release на закреплённом образе прошёл с `release:ok`
(77 записей, 0 отличий). `psp-fixup-imports` прошёл чисто, компиляторы
C/C++ выдали 0 предупреждений. Ассемблер повторил 10 предупреждений
о нулевой `.space` в `mips_stub.S`. Heap при запуске остался
11 040 156 B на PSP-1000 и 39 351 708 B на PSP Go.
`gbadhoc_me.prx` использован из 3.4g без пересборки.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 416 061 | `1ca4a977e688f1f10c11d4679968552cc00b2ad37144a2a2755713989131ae62` |

## Шаг 3.5b — декодирование GE OBJ и Scale2x Sharp на ME

В замере 3.5 на PSP Street при 222 МГц декодирование GE OBJ занимало
1 419 мкс на кадр, а `me_busy_us` составлял 11–15 мс.

- Четыре цикла декодирования строк тайлов и `ge_ppu_decode_objs`
  собраны с `-O2` в `.text.fe_cold2.geppu`. Развёртка 4 bpp через
  `ge_ppu_store4` встроена в циклы. Остальной код GE PPU собран с
  `-Oz`. Секция GE PPU выросла на 344 B.
- Scale2x Sharp обрабатывает крайние пары отдельно для чётных
  выровненных строк. Внутренний цикл сохраняет 32-битную проверку
  совпадения верхней и нижней пар. При совпадении левого и правого
  соседей пикселя верхний и нижний соседи не читаются. Правый защитный
  столбец берётся из последнего пикселя каждой строки.
- В `ME_SCALE2X_FROM_OUT` сумма 120 слов каждой из 160 строк
  вычисляется внутри масштабирования. Повторный проход по 76,8 КиБ
  исходного кадра после масштабирования устранён.

В Docker `gcc:13` прошли `test_ge_ppu`, `test_scale2x` и
`ci_greps R6`. Пиксели совпали с эталоном. Отдельная проверка той
же суммы, которую считал старый цикл, прошла на кадрах 240×160
с шагом 240 и 256 пикселей. Дополнительно проверена строка нечётной
ширины с чередующимся выравниванием. Санитайзеры не включались.

Первая строгая линковка остановилась только на пине `ro`.
По карте линковки `layout_lock.py regen release --move` перенёс его
с `0x08adeb30` на `0x08adeeb0` (+896 B, gap 0).
`layout_lock.py write` обновил `netpacket_iface` с `0x1b08` до
`0x1e88`. Аппаратный замер времени кадра и A/B нового размещения
остаются открытыми.

Повторная чистая release-сборка на закреплённом образе пересобрала ME
PRX и прошла с `release:ok` (77 записей, 0 отличий). `psp-fixup-imports`
прошёл чисто, компиляторы C/C++ выдали 0 предупреждений. В
`mips_stub.S` повторились 10 предупреждений ассемблера о нулевой
`.space`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 416 061 | `ae727c75ee6829ada9912a47418c461856da0d4ae72fbbcd043e6d5a1610d916` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.1 - GE PPU для GBA Mode 3 и Mode 5 (15-битный bitmap)

`ge_ppu_check` теперь общий для Mode 3/4/5; старое имя
`ge_ppu_check_mode4` осталось обёрткой, поэтому тесты Mode 4 не менялись.
В `ge_ppu_plan` добавлено поле `mode`. Видимая область в mid-frame логе
VRAM своя у каждого режима:

- Mode 3: страницы нет, видимы `0x00000..0x12C00` (240×160×2);
- Mode 4: видимая страница `0x0000`/`0xA000`, `0x9600` байт;
- Mode 5: видимая страница `0x0000`/`0xA000`, `0xA000` байт (160×128×2),
  запись в скрытую страницу игнорируется.

OBJ VRAM `0x10000..0x18000` проверяется при включённых OBJ, как раньше.
Правило «в bitmap-режимах существуют только тайлы 512+» стало параметром
`ge_ppu_obj_parse` (в Mode 0 оно не действует - шаг 4.2a).

`video_psp.c`: страница битмапа конвертируется в `GU_PSM_5650` с шагом
256 в статический буфер `g_ge_ppu_bm16` (для NATIVE - два пикселя за
32-битное слово, иначе по пикселю через модель цвета).
`ge_ppu_bitmap_modes` рисует фон, OBJ позади/впереди BG2 и сам битмап; при
движении палитры OBJ кадр делится на полосы, как в Mode 4.
`ge_ppu_obj_range` ставит scissor полосы, поэтому спрайт, пересекающий
несколько полос, не смешивается дважды. В `ge_ppu_backdrop_bands` фон
обновляется только по записям палитры с индексом 0 (раньше - по любой
записи).

`test_ge_ppu.c`: добавлены проверки Mode 3/5 (элигибельность, страницы,
скрытая страница в логе VRAM, OBJ-тайлы < 512 в bitmap-режимах) и
конверсии цвета (NATIVE/LUT/BW и парная функция) против независимой
модели.

Тесты в Docker `gcc:13`: `test_ge_ppu` - ok, `run_ff_tests.py` - PASS
(12/12 мутантов пойманы), `ci_greps R6` - green (77 функций, вызываемых
только из main; 0 новых без noinline + section).

Чистая release-сборка: строгая линковка остановилась только на пине
`ro` (`.text.fe_cold2.geppu` вырос). `layout_lock.py regen release
--move ro=0x08ae1002` поставил пин с gap 0 (было `0x08adeeb0`, +4434 B).
`layout_lock.py write` перезаписал `me_replay_lines`, `pipe_latch#1`,
`netpacket_iface` и `_end`. Аппаратный A/B нового размещения не
проводился. Итог: `release:ok` (77 записей, 0 отличий), 0 предупреждений
C/C++, `psp-fixup-imports` чисто.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 449 | `6ebebf9ca8adbdfad8f9c620fec1aab805a9bcd84700ad5f5c3b33d6bad98307` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.2a - GE PPU для GBA Mode 0 (четыре тайловых BG + OBJ)

`ge_ppu.h`: индексы `REG_BG0CNT..BG3CNT` (0x04..0x07) и
`REG_BG0HOFS..BG3VOFS` (0x08..0x0F) сверены с `gba_memory.h`. Новые
причины отказа: `GE_WHY_BG_CNT` (маска BG или `BGxCNT` изменились
посреди кадра), `GE_WHY_BANDS` (больше полос, чем `GE_PPU_MODE0_MAX_BANDS`
= 16), `GE_WHY_ATLAS` (атлас тайлов переполнен). В `ge_ppu_plan` -
`bg_mask`, `bg_prio/char_base/screen_base/screen_size/is8bpp[4]` и
`st_blend`.

`ge_ppu_mode0_bands` объединяет полосы палитры и полосы смены
`HOFS`/`VOFS` включённых BG (до 16), поэтому построчные параллакс-эффекты
чисто откатываются на ME, а редкие смены скролла рисуются полосами.
`ge_ppu_bg_band` проходит карту во всех четырёх размерах (256×256 ..
512×512) по раскладке экранных блоков GBA, с h/v-flip, банком палитры и
переносом адреса на 64 КиБ области BG. `ge_ppu_layer_order` даёт порядок
слоёв полосы (приоритет 3→0, BG 3→0, затем OBJ этого приоритета),
`ge_ppu_tile_copy` раскладывает тайл в атлас 256 текселей (строки 128/256
байт). В Mode 0 действует правило «все тайлы OBJ 0..1023», в bitmap-режимах
- прежнее «только 512+».

`video_psp.c`: общий пул памяти под bitmap Mode 3/5 и атласы Mode 0
(T4 32 КиБ + T8 64 КиБ), таблицы слотов на каждый BG. В атлас попадают
только реально видимые тайлы кадра. 4bpp-слой рисуется по банкам:
`sceGuClutMode(GU_PSM_8888, 0, 0x0F, bank)` (по `pspgu.h` итоговый индекс
`((pixel >> shift) & mask) | (csa << 4)`), одна загрузка CLUT на смену
содержимого, до 16 вызовов `sceGuDrawArray` на слой. OBJ вставляются между
BG по приоритету, scissor полосы не даёт спрайту смешаться дважды.
H/v-flip - перестановка UV в спрайтовых вершинах.

`test_ge_ppu.c`: элигибельность Mode 0 (маска BG, `BGxCNT`, mosaic,
window, blank, BLDCNT, смена режима), проверка областей VRAM
(charblock/screenblock/OBJ), тайл OBJ 0, полосы скролла и их лимит,
слияние полос палитры и скролла, порядок слоёв, независимый попиксельный
эталон GBA для всех 4 размеров карты, 4/8 bpp, flip, ненулевых
`HOFS`/`VOFS`, композит 4 BG + OBJ через полосы палитры и скролла, и
раскладка тайла в атлас.

Тесты в Docker `gcc:13`: `test_ge_ppu` - ok, `run_ff_tests.py` - PASS
(12/12 мутантов), `ci_greps R6` - green (0 новых функций без
noinline + section).

Чистая release-сборка: пин `ro` перенесён с `0x08ae1002` на
`0x08ae1b42` (gap 0, +2880 B, страница не потрачена);
`layout_lock.py write` обновил `netpacket_iface` (0x0b48). Итог:
`release:ok` (77 записей, 0 отличий), 0 предупреждений C/C++,
`psp-fixup-imports` чисто. Аппаратный A/B нового размещения не
проводился. Свободная куча PSP-1000: 10 908 636 B.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 449 | `bece13258cbbeb6928e762206d8b26c72ca403b24fa01af3082fd3cc7654d1e9` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.2a-hotfix - слот атласа в отрисовке тайлов и запас display list

- `ge_ppu_bg_layer` не переводил номер тайла GBA в слот атласа перед
  отрисовкой: `ge_ppu_tile_emit` считает UV из `t->tile`, а атлас
  заполняется слотами из `g_ge_slot4`/`g_ge_slot8`. Теперь после обхода
  полосы каждый тайл переназначается через таблицу слотов своего BG.
- `ge_ppu_tile_batch`: `ge_tile_vtx` - 10 байт, две вершины на тайл =
  20 байт = 5 слов, поэтому резерв `ge_ppu_room` поднят с `cnt * 4` до
  `cnt * 6` слов (плюс накладные расходы draw).

`test_ge_ppu` и `ci_greps R6` - green. Чистая release-сборка: пин `ro`
перенесён с `0x08ae1b42` на `0x08ae1bc2` (gap 0, +128 B, страница не
потрачена); `layout_lock.py write` обновил `netpacket_iface`
(`0x0bc8`). Итог: `release:ok` (77 записей, 0 отличий), 0 предупреждений
C/C++. Аппаратный A/B нового размещения не проводился.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 449 | `bfd2d52ce2c41a64dbc0aee44bdca765936aed93ec541b902716a929a9ab0eb7` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.3a - заголовок сессии perf_log.csv, окна и BLDCNT на GE (Mode 0/3/4/5)

`perf_log.csv` теперь начинается строкой-комментарием на каждую загрузку игры:
`# session build=... time=YYYY-MM-DD HH:MM:SS game=<имя ROM>`; колонки не
изменились, а строка начинается с `#`, поэтому читатели CSV её пропускают.
`perf_log_session` (pacing.a, холодная `.text.sorted.fe_perf`) берёт базовое имя
ROM, локальное время PSP (`sceRtcGetCurrentClockLocalTime`, при ошибке
`0000-00-00 00:00:00`) и дописывает строку; если файл пуст, сначала пишется
шапка колонок. `PERF_TAG` приходит из `tools/build.sh` (`step4.3-<версия>`) в
`psp/Makefile`, где есть запасной вариант с коротким хешем или `dev`.
`session_load` вызывает это в конце загрузки и обнуляет `g_perf`, так что первая
строка игры - `t_s = 1`.

Окна: `WIN0`/`WIN1` разрешены, если `OBJWIN` выключен и все регистры окон
(`WIN0H..WINOUT`) постоянны по кадру; `ge_ppu_window_rects` разбивает полосу на
непересекающиеся прямоугольники с 6-битной маской (BG0..BG3, OBJ, SFX) по
семантике video.cc (вложенность WIN0 > WIN1 > WINOUT, инвертированные окна при
left > right, клампы, пустые окна, 227-особенности Y). Каждый прямоугольник
рисуется своим scissor, слои фильтруются маской.

BLDCNT: `ge_ppu_bld_plan` проверяет постоянство `BLDCNT`/`BLDALPHA`/`BLDY` по
кадру и решает, можно ли эффект нарисовать точно: no-op (режим 0; alpha при
EVA >= 16 и EVB = 0 или без 1st-target; fade при EVY = 0), точный alpha (не
более одного 1st-target слоя, всё под ним и фон - 2nd target) или точный
fade (все слои и фон - 1st target, поверх рисуется белый/чёрный четырёхугольник
с фиксированными факторами EVY и 16-EVY). Несогласованные случаи откатываются
с `GE_WHY_BLD`.

Тесты `test_ge_ppu`: разбиение окон попиксельно сверено с независимой моделью
вложенных проходов video.cc, проверены инверсия, клампы, пустые окна, WIN0+WIN1,
отказ OBJWIN и средней записи регистров; для BLDCNT - no-op, 0x3e41, отказ
0x0250, OBJ поверх 2nd target, средняя смена, белый/чёрный fade и неполный fade.

Пины: код во главе frontend вырос, и строгая линковка остановилась на `fe_common`,
`fe_tail` и `core`. `layout_lock.py regen release --move` поставил все пины
(включая `ro`) на их естественные адреса с gap 0, без траты страницы:
`fe_common` 0x0897cbb8, `fe_tail` 0x089ee204, `core` 0x08a35e20, `ro` 0x08ae092a.
`write` перезаписал 8 значений `at` (pace_frame, roster_valid, fe_host_reset,
hex_val, pte_mutex_check_need_init, me_replay_lines, pipe_latch#1,
netpacket_iface). Аппаратный A/B нового размещения не проводился.

Docker `gcc:13`: `test_ge_ppu` ok, `run_ff_tests.py` PASS (12/12 мутантов),
`ci_greps R6` green. Чистая release-сборка: `release:ok` (77 записей,
0 отличий), 0 предупреждений C/C++, свободная куча PSP-1000 10 916 828 B.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 424 257 | `56aa87b09359c929544883319cb1d7c9a259cd95fb638701eea00968e7f533c6` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.3b - аффинные тайловые BG (Mode 1/2) и аффинный BG2 в Mode 3/4/5

`ge_ppu.h`: `aff_mask`, `aff_size[2]`, `aff_wrap[2]`, `bm_affine` в плане;
`ge_ppu_aff` (24.8-референс, матрица 8.8, размер источника, wrap) и
`ge_ppu_aff_poly` - экранная полоса режется по прямоугольнику источника
(если нет wrap) и выдаётся веером треугольников; вершины несут UV,
снятые в координатах GBA (целый x - центр пикселя), а к GE позиции
сдвигаются на полпикселя, поэтому линейная интерполяция текстуры
попадает ровно в целый источник GBA.

Mode 1/2: матрица BGxPA..PD постоянна по кадру (иначе `GE_WHY_AFFINE`),
референс читается построчно из affine_line (или шагается от seed). Карта
128x128 или 256x256 материализуется в T8 (8-битные записи карты поверх
8-битных тайлов); 512x512 и 1024x1024 не влезают в пул и откатываются с
`GE_WHY_ATLAS`. Пул кадра делится: карты аффинных слоёв, затем T4-атлас,
затем T8; если текст и аффинная карта не влезают - откат.

Mode 3/4/5: аффинный BG2 теперь рисуется полигоном по тем же правилам
(bitmap 240x160 / 160x128, CLAMP), с обрезкой по границам битмапа.

Тесты: Mode 1 plan (метаданные, отказ 512, средняя смена матрицы,
построчный референс без полос, полосы текста, HOFS аффинного BG не делит,
VRAM char/map), Mode 2 (две аффинные BG, построчный Mode-7 референс BG3,
полоса палитры), Mode 4 с масштабом 2x (полигон против попиксельного
эталона) и общая проверка `ge_ppu_aff_poly` для wrap/no-wrap/flip/поворота
против независимой попиксельной модели.

Пины: строгая линковка остановилась на fe_common/fe_tail/core/ro.
`layout_lock.py regen release --move` поставил все четыре на естественные
адреса с gap 0, без страницы: fe_common 0x0897d284, fe_tail 0x089ee8d0,
core 0x08a36500, ro 0x08ae1cfe. `write` перезаписал 7 значений `at`.
Аппаратный A/B не проводился.

`test_ge_ppu` ok, `run_ff_tests.py` PASS (12/12), `ci_greps R6` green.
Чистая release-сборка: `release:ok` (77 записей, 0 отличий), 0
предупреждений C/C++. Свободная куча PSP-1000: 10 900 444 B.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 449 | `0fc48dbf5285e86e77ea0f6fe52aef74cd7fa3c7061e09526142186c87fbc0b6` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.3b-hotfix - z-координата аффинных вершин и порядок ge_ppu_room в fade

- `ge_ppu_aff_vtx` был 16 байт (`u,v,x,y`), но формат GE
  `GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D` всегда читает
  три координаты позиции `(x, y, z)` = 20 байт (5 слов) на вершину.
  Добавлено поле `float z`, которое `ge_ppu_aff_poly` заполняет нулём;
  резерв `ge_ppu_room` в `ge_ppu_aff_submit` поднят с `n * 4` до `n * 6`.
- `ge_ppu_fade`: `ge_ppu_room(24)` перенесён в начало функции, до
  `sceGuDisable`/`sceGuEnable(GU_BLEND)`/`sceGuBlendFunc`, чтобы перезапуск
  display list не сбросил состояние смешивания перед `sceGuDrawArray`.

`test_ge_ppu` и `ci_greps R6` - green. Чистая release-сборка:
`release:ok` (77 записей, 0 отличий), 0 предупреждений C/C++.
Пины после роста кода: `fe_common` 0x0897d290, `fe_tail` 0x089ee8dc,
`core` 0x08a36500, `ro` 0x08ae1d2a (gap 0), без траты страницы;
`layout_lock.py write` перезаписал roster_valid, fe_host_reset, hex_val и
netpacket_iface. Аппаратный A/B нового размещения не проводился.
Свободная куча PSP-1000: 10 892 252 B.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 449 | `57d6abac61fab34400cb61ef9f5ac92ad35b35a9c56c0ac31e49909e16ab7192` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.4a - фикс краша `ge_ppu_room()`, буфер 24K, ускорение Mode 0/1/2 и фикс ложного BG `MOSAIC`

- **Краш-фикс `ge_ppu_room()` и устранение `syncs=2`**:
  - В `ge_ppu_room(int words)` после перезапуска display list исправлено
    `g_ge_words = 128;` на `g_ge_words = 128 + words;` (ранее резерв, вызвавший
    перезапуск, не учитывался в новом списке и переполнял `gu_list`).
  - `gu_list[2][8192]` расширен до `gu_list[2][24576]` (96 КБ на список, +128 КБ BSS);
    порог `ge_ppu_room()` поднят с `7200` до `22500` слов.
  - `ge_ppu_tile_batch()` разбивает вывод на чанки не более `400` тайлов
    (`GE_PPU_TILE_CHUNK`, максимум `32 + 400 * 6 = 2432` слова на вызов).
  - В `ge_ppu_obj_range()` после `ge_ppu_room()` повторно выставляется `sceGuScissor`,
    так как `ge_ppu_target_begin()` сбрасывает scissor на полный экран.
- **Ускорение Mode 0/1/2 (`ge_ppu.h`, `video_psp.c`)**:
  - `GE_PPU_HOT` (`-O2`, `noinline`, секция `.text.fe_cold2.geppu`) применён к
    `ge_ppu_tile_copy`, `ge_ppu_bg_band` (`ge_ppu.h`) и `ge_ppu_tile_emit`,
    `ge_ppu_tile_batch`, `ge_ppu_atlas_build`, `ge_ppu_aff_map_build` (`video_psp.c`).
  - В `ge_ppu_tile_copy` добавлен выровненный путь копирования строками по `uint32_t`
    (1 слово на строку 4bpp, 2 слова на строку 8bpp) через `__builtin_memcpy` и
    `GE_PPU_ROW_ALIGNED` с побайтовым fallback для невыровненных указателей.
  - В `ge_ppu_aff_map_build` добавлен выровненный путь с копированием по 2 `uint32_t`
    на 8-пиксельную строку и проверкой выравнивания один раз вне циклов.
  - В `ge_ppu_bg_layer` добавлена маска `uint16_t bank_mask`, чтобы вызывать
    `ge_ppu_tile_batch` только для реально используемых 4bpp-банков; пропуск
    повторной сборки `ge_ppu_t4_palette`, если `g_ge_clut_cur == GE_CLUT_BG_T4`.
  - В `ge_ppu_atlas_build` сброс `g_ge_slot4`/`g_ge_slot8` заменён на `memset`
    только для нужной таблицы неаффинных активных BG.
- **Фикс ложного BG `MOSAIC` (`ge_ppu.h`)**:
  - В `ge_ppu_check()` флаг `GE_WHY_MOSAIC` для BG (в режимах 0/1/2 и 3/4/5) теперь
    ставится только при установленном бите `BGxCNT & 0x40u` **и** ненулевом размере
    BG-мозаики `(r[GE_REG_MOSAIC] & 0x00FFu) != 0`.

Тесты: `test_ge_ppu` расширен проверками BG-мозаики с размером 0 (включая случай с
ненулевым OBJ-mosaic) и ненулевым H/V-размером для Mode 0/3/4/5, а также попиксельной
сверкой выровненного 32-битного и невыровненного путей `ge_ppu_tile_copy` (4bpp/8bpp).
Docker `gcc:13`: `test_ge_ppu` ok (`-std=c99 -O2 -Wall -Wextra -Werror`),
`run_ff_tests.py` PASS (12/12 мутантов), `ci_greps R6` green (`0` нарушений).

Чистая release-сборка (закреплённый образ): `release:ok` (77 записей, 0 отличий),
`abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++. Ни один пин не сдвинулся;
`layout_lock.py write release` обновил 3 значения `at` (`me_replay_lines` `0x0940 -> 0x1d00`,
`_ZL10pipe_latchv#1` `0x1400 -> 0x07c0`, `_end` `0x1b4c -> 0x198c`).
Свободная куча PSP-1000: 10 761 628 B (образ 13 334 924 B, floor 4 194 304 B).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `2a2453d5d2beb9918391c2fc4b791004599be331ce1a9ec3319a12a60f44e60f` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.4b - фиксы `perf_log.csv`, Mode 1/2 clipping/`BLDCNT`/band cap и буст 333 МГц на загрузке ROM

- **Фиксы `perf_log.csv` (`merend.d.inc.c`, `loop.inc.c`, `tools/build.sh`)**:
  - Добавлен монотонный счётчик `static unsigned g_perf_drawn;` в `merend.d.inc.c`,
    инкрементируемый в тех же 3 местах, что и `g_fps_drawn++` (никогда не сбрасывается
    экранным FPS-чипом). В `loop.inc.c` `g_perf.drw0` и `drw` теперь считаются по
    `g_perf_drawn`, поэтому `drw_fps` показывает реальную частоту отрисованных кадров.
  - В `tools/test_ff_pipeline.c` добавлен стаб `g_perf_drawn` рядом с `g_fps_drawn`.
  - В `tools/build.sh` `PERF_TAG` вычисляется на хосте до запуска Docker как
    `step4.4b-$(git rev-parse --short HEAD 2>/dev/null || echo "$BUILD_VERSION")`
    (проверено в ELF: `step4.4b-0111576`).
- **Фиксы визуальных багов Golden Sun Mode 1 (`ge_ppu.h`, `video_psp.c`)**:
  - Добавлен pure-C хелпер `ge_ppu_tile_clip()` в `ge_ppu.h`, вызываемый из
    `ge_ppu_tile_emit()` в `video_psp.c`: тайл отсекается по `[0, 240] x [0, 160]`
    с пропорциональной коррекцией `u0/u1`, `v0/v1` и учётом `H-flip` / `V-flip`,
    чтобы PSP GE 16-bit 2D sprites никогда не получали отрицательные `x`/`y`.
  - В `ge_ppu_check()` маска слоёв для `BLDCNT` изменена с `mode == 0u` на
    `mode <= 2u`, чтобы Mode 1 и Mode 2 проверяли все включённые BG (а не только BG2).
- **Защита от анти-оптимизации GE на тяжёлых multi-band кадрах (`ge_ppu.h`)**:
  - `GE_PPU_MODE0_MAX_BANDS` снижен с `16` до `4`; в Mode 2 также проверяется
    `plan->bands.n > GE_PPU_MODE0_MAX_BANDS` → `GE_WHY_BANDS`. Простые сплиты 1–4
    полосы остаются на GE, тяжёлые 12-полосные эффекты уходят на более быстрый ME.
- **Временный буст 333 МГц на загрузке ROM (`session.inc.c`)**:
  - В `session_load()` перед `fe_host_boot(cfg)`: если `psp_clock_mode()` не
    `PCFG_CLOCK_SYSTEM` и ниже `333`, а текущий клок `< 333`, временно вызывается
    `scePowerSetClockFrequency(333, 333, 166)`; сразу после `fe_host_boot(cfg)`
    (на успехе и на ошибке) вызывается `psp_clock_apply("rom_loaded")`.

Тесты: `test_ge_ppu` расширен `test_tile_clip()` (отрицательные/краевые оффсеты,
все комбинации flip, полный попиксельный перебор краёв, fully offscreen) и
`test_mode1_bld_and_bands()` (Mode 1 `BLDCNT` для BG0/BG1/BG2, alpha и fade,
лимит 4 полос в Mode 0/1/2).
Docker `gcc:13`: `test_ge_ppu` ok (`-std=c99 -O2 -Wall -Wextra -Werror`),
`run_ff_tests.py` PASS (12/12 мутантов), `ci_greps R6` green (`0` нарушений).

Чистая release-сборка (закреплённый образ): `release:ok` (77 записей, 0 отличий),
`abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++. Ни один пин не сдвинулся,
страница не потрачена; `layout_lock.py write release` обновил 1 значение `at`
(`pace_frame` `0x07f8 -> 0x07f4`).
Свободная куча PSP-1000: 10 761 628 B (образ 13 334 924 B, floor 4 194 304 B).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `4c6885ecfee5307427e958f42190d6040e171ccc8f00bb8dd86afbd9f711a4e3` |
| `gbadhoc_me.prx` | 144 802 | `9350665e6ee5229a55dff723531e095c3132ee83ce1d41f2a31860c97fd84949` |

## Шаг 4.5 - умная маршрутизация GE (Mode 0 vs Mode 1/2) и ускорение ME-рендерера (`gbadhoc_me.prx`)

- **Умная маршрутизация GE (`gpsp/psp/ge_ppu.h`, `gpsp/tools/build.sh`)**:
  - `GE_PPU_MODE0_MAX_BANDS` возвращён к `16` для **Mode 0** (Metroid Fusion
    остаётся на GE при 57 `drw_fps` вместо отката на ME при 27 `drw_fps`).
  - Добавлен `GE_PPU_AFF_MAX_BANDS = 2` для **Mode 1 и Mode 2**: если
    `plan->bands.n > 2` — откат на ME (`GE_WHY_BANDS`).
  - Для **Mode 1 и Mode 2** порог `aff_size` снижен с `> 1u` до `>= 1u`
    (`GE_WHY_ATLAS`): аффинные карты 256×256 и больше остаются на ME (на
    222 МГц Main CPU их материализация роняет Golden Sun с 51 до 27–33 FPS),
    на GE остаются только 128×128 с `<= 2` полосами.
  - `PERF_TAG` в `tools/build.sh` обновлён до
    `step4.5-$(git rev-parse --short HEAD 2>/dev/null || echo "$BUILD_VERSION")`
    (в ELF: `step4.5-2bc0c4a`).
- **Ускорение программного ME-рендерера (`gpsp/video.cc`, `gpsp/psp/me/me_render_glue.cc`)**:
  - Под `#ifdef ME_PRX_BUILD` в `video.cc` добавлен макрос
    `ME_HOT __attribute__((optimize("O2")))` (пустой для основного EBOOT,
    поэтому `gpsp_libretro_psp1.a` и `layout.lock` не затронуты). Помечены
    горячие внутренние циклы: `render_scanline_text_fast`,
    `render_affine_background`, `render_object`, `merge_blend`,
    `merge_brightness`. Холодный/редкий код (mosaic, dispatch, windowobj)
    оставлен на `-Os`.
  - В `me_replay_lines()` под `#ifdef ME_PRX_BUILD` 160 вызовов `memcpy` на
    кадр для копирования `io_registers` (128 Б) заменены на встроенный цикл
    по `u32` (с fallback на `memcpy` при невыровненных указателях).
  - В `me_render_glue.cc` полная перезапись VRAM mirror (96 КБ при
    `!d->vram_clean`, включая каждый ME-кадр после GE-кадра) переведена с
    `memcpy` на `me_copy_span` (`cache 0x18` Create Dirty Exclusive +
    выровненные 16-словные строки).

Дельта `.text` (закреплённый `pspdev/pspdev`, `ME_CATCH=1`):
- `video.o`: `107 518 -> 120 182 B` (`+12 664 B`, `+11.8%`). При этом
  `render_scanline_text` уменьшилась с `~2.4 KB` до `~0.85 KB` (холодный
  mosaic отделился от горячего `render_scanline_text_fast` `~1.5 KB` на
  специализацию); `render_affine_background` выросла лишь на `~16–48 B` на
  специализацию; `merge_brightness` `160–184 B`.
- `gbadhoc_me.elf`: `123 204 -> 135 792 B` (`+12 588 B`).

Тесты (Docker `gcc:13`): `test_ge_ppu` обновлен под Mode 0 (лимит 16) и
Mode 1/2 (лимит 2 полосы, макс. 128×128) — ok (`-std=c99 -O2 -Wall -Wextra -Werror`);
`test_scale2x` PASS (pre-existing warning `r_clamp` unused);
`run_ff_tests.py` PASS (12/12 мутантов); `ci_greps.py --rules R6` green (`0` нарушений).

Чистая release-сборка (закреплённый образ, `EBOOT.PBP` + `gbadhoc_me.prx`):
`release:ok` (77 записей, 0 отличий, правка `layout.lock` не потребовалась),
`abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++.
Свободная куча PSP-1000: 10 761 628 B (образ 13 334 924 B, floor 4 194 304 B).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `3ae6afb739d7a7c95ac0d245df196e789bff79198ac082dfd2a86c3c530ae816` |
| `gbadhoc_me.prx` | 156 786 | `b999d9bdb341b4b8c57923363a12245aba880375e10094fb63f4c0ade8723cff` |

## Шаг 5 - адаптивные режимы питания/производительности `Performance` и `Eco` (75–333 МГц)

- **Конфиг и UI (`gpsp/psp/config_psp.h`, `gpsp/psp/ui_psp.c`)**:
  - Добавлены режимы `PCFG_CLOCK_AUTO` (`1`, `"Performance"`) и
    `PCFG_CLOCK_ECO` (`2`, `"Eco"`); `PCFG_CLOCK_DEFAULT` оставлен `PCFG_CLOCK_333`
    для обратной совместимости конфигов и тестов.
  - Обновлены `pcfg_clock_snap()` (добавлен алиас `pcfg_clock_clamp()`),
    `pcfg_clock_step()` и `pcfg_clock_name()`: порядок цикла
    `System -> Performance -> Eco -> 222 MHz -> 333 MHz` (и обратный для `dir < 0`).
  - В `SET_CPUCLK` (`ui_psp.c`) нижняя строка показывает живую частоту и описание
    режима:
    - `Performance`: `"Performance: %d MHz now. Full 60 FPS, auto 75-333 MHz."`
    - `Eco`: `"Eco: %d MHz now. Steady 30 FPS to save battery, auto 75-333 MHz."`
    - При блокировке частоты со стороны CFW (`psp_clock_held()`) сохраняется
      сообщение `"Your CFW keeps the clock at %d MHz."`.
- **Чистый C-гувернер (`gpsp/psp/clock_gov.h`)**:
  - Единая безопасная дискретная лестница частот PSP (8 ступеней, `0..7`):
    `75 / 100 / 133 / 166 / 222 / 266 / 300 / 333` МГц (`scePowerSetClockFrequency(mhz, mhz, mhz / 2)`),
    общая для `Performance` и `Eco`.
  - `clock_gov_t` (`idx` старт `4` = `222 МГц`, `cool_windows`, `held`),
    `clock_gov_reset()` и чистая функция `clock_gov_decide()`:
    - Мгновенный форс на `333 МГц` при `ff_active || link_active`.
    - `Performance`: пропуск при `drawn < frames`.
    - `Eco`: ожидается 1 из 2 кадров (`drawn + 1 < frames / 2`) или падение
      темпа эмуляции (`emu_fps < 57`).
    - Быстрый пропорциональный разгон при `missed || busy_us > 14200` (не менее
      `+1` ступени, при потере `>= 2` кадров не менее `+2`).
    - Медленное предиктивное снижение (`pred_us < 13000` на 12 окнах подряд,
      `~3.0 с` запаса) без осцилляции.
- **Интеграция во фронтенд (`gpsp/psp/main_psp.c`, `fe/display.a.inc.c`, `fe/loop.inc.c`, `fe/session.inc.c`)**:
  - В `display.a.inc.c`: `psp_clock_is_adaptive()`, `psp_clock_held()`,
    сброс `g_gov` и `g_eco_skip` в `psp_clock_apply()` с установкой `222/111`,
    холодный `psp_clock_auto_apply()` (`noinline`, `.text.sorted.fe_perf`).
  - В `loop.inc.c`: при `period == 0 && !ff_engaged && !g_ff_uncapped && psp_clock_mode() == PCFG_CLOCK_ECO`
    чередуется `g_eco_skip` (`0, 1, 0, 1...`) через `fe_host_skip_override()`
    (FF-гейт `period != 0` не тронут, сброс при меню/паузе/старте сессии);
    раз в `~250 мс` вызывается `clock_gov_window_tick()` (`noinline`,
    `.text.sorted.fe_perf`) с защитой от пауз (`el > 1500000u`) и сбросом окна
    в `perf_window_reset()`.
  - `session.inc.c`: буст 333 МГц на загрузке ROM автоматически работает и для
    `PCFG_CLOCK_AUTO` (`1`) и `PCFG_CLOCK_ECO` (`2`), после `fe_host_boot()`
    возвращает `222 МГц` через `psp_clock_apply("rom_loaded")`; добавлен сброс
    `clock_gov_win_reset()` и `g_eco_skip = 0` при старте игры.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: обновлён до `stage5-$(git rev-parse --short HEAD ...)`
  (в ELF: `stage5-2466b9c`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (новый, `-std=c99 -O2 -Wall -Wextra -Werror`): `PASS`
  (безопасность лестницы, все 5 режимов `clamp`/`step`/`name`, быстрый прыжок
  вверх с 75 МГц, 12-оконный гистерезис, граница без осцилляции, `Eco` 1-of-2
  без ложного разгона, падение темпа `< 57 FPS`, оверрайды `ff`/`link`, гарды).
- `test_ge_ppu` (`-std=c99 -O2 -Wall -Wextra -Werror`): `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).
- `test_session_reset.py`: `PASS`.

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
`layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся,
страница не потрачена; `layout_lock.py write release` обновил 3 не-пин записи:
`size frame_loop` `22600 -> 22992`, `at pace_frame` `0x07f4 -> 0x08a4`,
`at netpacket_iface` `0x0d08 -> 0x0d28`), `abi_asserts weaknm [release]: ok`,
0 предупреждений C/C++.
Свободная куча PSP-1000: 10 761 628 B (образ 13 334 924 B, floor 4 194 304 B).
В ELF проверены строки `stage5-2466b9c`, `"Performance: %d MHz now. Full 60 FPS, auto 75-333 MHz."` и `"Eco: %d MHz now. Steady 30 FPS to save battery, auto 75-333 MHz."`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `ad3aae867c4f1d09f2ff92b3d7206cb723d3be7b273cc776b3dc9e86a2c505c7` |
| `gbadhoc_me.prx` | 156 786 | `b999d9bdb341b4b8c57923363a12245aba880375e10094fb63f4c0ade8723cff` |
| `gpsp_adhoc.elf` | 7 734 372 | md5 `02e473f80887e65b986d0b3a57141f24` |

### Шаг 5 hotfix — допуск ±3 МГц при проверке частоты PLL (`display.a.inc.c`)

- На реальном железе PSP деление PLL округляет `scePowerGetCpuClockFrequency()`
  на 1–2 МГц для промежуточных ступеней (75/100/133/266/300 МГц могут
  читаться как 74/99/132/265/299 МГц), из-за чего строгое `!= target_mhz`
  ошибочно ставило `g_gov.held = 1` и замораживало гувернер на низкой частоте.
- Добавлен хелпер `psp_clock_near(int a, int b)` (`|a - b| <= 3`).
- В `psp_clock_auto_apply()` добавлен ранний выход при `psp_clock_near(cur, target_mhz)`
  и выставление `g_gov.held = 1` только при `!psp_clock_near(scePowerGetCpuClockFrequency(), target_mhz)`.
- В `psp_clock_apply()` для адаптивных режимов: `g_gov.held = !psp_clock_near(scePowerGetCpuClockFrequency(), 222);`.
- Release-сборка (закреплённый образ): `layout.lock [release] OK` (77 записей,
  0 отличий; ни один пин не сдвинулся, `layout_lock.py write release` обновил
  `at pace_frame` `0x08a4 -> 0x08a8`), `abi_asserts weaknm [release]: ok`,
  0 предупреждений C/C++. `gbadhoc_me.prx` без изменений.
- Свободная куча PSP-1000: 10 761 628 B (образ 13 334 924 B, floor 4 194 304 B).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `49a1addc9155414e8423620bd6284ed93fb38b41baec326ff59ada2b3d0392b9` |
| `gbadhoc_me.prx` | 156 786 | `b999d9bdb341b4b8c57923363a12245aba880375e10094fb63f4c0ade8723cff` |
| `gpsp_adhoc.elf` | 7 734 864 | md5 `ccb09632817107cd33954d4da034a3ac` |

### Шаг 5.1 — Поставка 1: монотонная телеметрия, RAM ring (`perf_log_v2.csv`) и 2 Hz OSD (`ASTRA_IMPLEMENTATION.md` 1A–1C)

- **Синхронизация baseline тестов (`gpsp/tools/test_lowlat_policy.c`, `gpsp/tools/test_ff_pipeline.c`)**:
  - До правок production-кода подтверждено: `run_ff_tests.py` PASS (12/12 мутантов), `test_lowlat_policy.py` FAIL (`error: 'g_perf_drawn' undeclared`).
  - Добавлен `static unsigned g_perf_drawn;` в `test_lowlat_policy.c` и минимальные стабы для `perf_gu_begin`/`perf_gu_end`/`perf_me_busy_note`/`perf_ge_note`.
- **Монотонная телеметрия без двойного учёта GU (`pacing.a.inc.c`, `pacing.c.inc.c`, `pacing.d.inc.c`, `merend.d.inc.c`, `misc.c.inc.c`, `loop.inc.c`)**:
  - Сбрасываемая структура `perf_win` заменена на три независимые: `perf_totals_t` (накопительные `emu_done`, `draw_done`, `ge_attempt`, `ge_accept`, `me_post`, `core_exclusive_us`, `gu_host_us`, `me_wait_us`, `me_lower_us`, `me_upper_us`), `perf_inflight_t` (`post_us`, `last_busy_us`, `active` — не сбрасывается закрытием окон CSV/OSD/governor) и независимые `perf_snapshot_t` для CSV (1000 мс), OSD (500 мс) и governor (250 мс).
  - Устранён ложный `+1 FPS`: `emu_done` увеличивается только по проверенной дельте `fe_host_frame_count() == 1` вокруг `fe_host_run_frame()`; при скачках, `state_load`, `reset` и входе в меню снапшоты чисто переякориваются (`perf_mark_discont()`).
  - Устранён двойной учёт GU: `perf_gu_begin()`/`perf_gu_end()` со счётчиком глубины `g_perf_gu_depth` охватывают проверку/рендер GE PPU (включая отказы), `vid_gu_flush()`, отложенный и loop-top present, `ll_present()`, `dfr_present()`, `vid_swap()` и CPU fallback present (`vid_draw_frame()`). `core_exclusive_us` вычитает вложенные `gu_host_us` и `me_wait_us` из длительности `fe_host_run_frame()`.
  - Замер ME перенесён на фактическую публикацию `me_host_post_render()` (`post_us`), с отслеживанием `last_busy_us` при опросах и закрытием на первом `me_host_idle()` в честные границы `me_lower_us` / `me_upper_us`.
  - Исправлен учёт прямого пути GE (`dst1 == NULL` в `merend.d.inc.c`): теперь инкрементируются `g_fps_drawn` и `g_perf_drawn`.
  - `clock_gov_window_tick()` читает чистые дельты из `perf_totals_t` (`core_exclusive_us + gu_host_us` и среднее `(me_lower_us + me_upper_us) / 2`) без связи с закрытием CSV-окна.
  - Для попадания в slack до `fe_head` (0x089392d0) без сдвига пинов вычисления окон переведены на чистую 32-битную арифметику, дубль вызова `clock_gov_decide()` убран, а три редкие функции (`perf_mark_discont`, `perf_session_reset`, `perf_log_session`) и `perf_me_idle` размещены в `.text.fe_cold2`.
- **Zero-I/O RAM ring (`gpsp/psp/perf_store.c`, `gpsp/psp/perf_store.h`, `gpsp/psp/Makefile`, `session.inc.c`, `power.c.inc.c`, `teardown.inc.c`)**:
  - Фиксированный буфер на 512 строк (`sizeof(perf_row_t) == 108 <= 128`, ~54 KiB в обычной `.bss`, не `.sbss` и не GE volatile pool).
  - Во время игры выполняется только `perf_ring_push(&row)` — 0 вызовов `fopen/fseek/fprintf/fclose`. При переполнении перезаписывается старейшая строка и увеличивается `lost_rows`.
  - Функции `perf_store.c` размещены в `.text.fe_cold2` (0 байт роста в `fe_tail`).
  - Сброс в `<base>/perf_log_v2.csv` (24 совместимые колонки + `clock_mode,bus_mhz,target_mhz,me_lower_us,me_upper_us,max_frame_us,ge_attempt,ge_accept`, заголовок `# session schema=2 ...` и `# lost_rows=N`) выполняется только в `menu_open()` (при `count > 0`) и `session_end()` (`teardown.inc.c`). Power/suspend коллбэки файловый I/O не выполняют.
- **Компактный 2 Hz OSD-оверлей (`loop.inc.c`, `osd_psp.c`)**:
  - Обновление каждые 500 мс (4-бакетное скользящее окно 2.0 с для `emu10`/`draw10`, 2-бакетное 1.0 с для `C%`/`M%`/`G%`, живой `scePowerGetCpuClockFrequency()`): `"%u.%u (%u.%u) %uMHz C%u%% M%u%% G%u%%"` (суффиксы `pg`/`s`/`x`/`j`/`f` только при `g_pcfg.bench_mode`).
  - В `osd_side_batt()` запрещено «проглатывать» строку с `"MHz"`; в `osd_draw_body()` `chip_ff_txt` сдвигается на строку ниже при потенциальном перекрытии с `chip_fps_txt`.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: обновлён до `stage5.1-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.1-eb9e3a0`).

Тесты (Docker `gcc:13`):
- `test_clock_gov`: `PASS`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `perf_store` smoke (`sizeof=108`, 512 строк, `lost=8`, header/schema=2/overflow): `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена; `layout_lock.py write release` обновил 2 не-пин записи: `size frame_loop` `22992 -> 22596`, `at pace_frame` `0x08a8 -> 0x09c4`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++, `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 712 476 B (образ 13 384 076 B, floor 4 194 304 B).
- В ELF проверены строки `stage5.1-eb9e3a0`, `%u.%u (%u.%u) %uMHz C%u%% M%u%% G%u%%`, `%s/perf_log_v2.csv`, `# session schema=2 build=%s time=%s clock_mode=%d smooth=%d game=%s`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `29f708aa328d8604c3c7bb5ba4a86bf68ff840dbd2a3da9528447c596787d463` |
| `gbadhoc_me.prx` | 156 786 | `b999d9bdb341b4b8c57923363a12245aba880375e10094fb63f4c0ade8723cff` |
| `gpsp_adhoc.elf` | 7 747 224 | md5 `94a047795e47aed20874cdab1b57283a` |

### Шаг 5.2 — Поставка 2: Mailbox v4, устранение гонки `0x81 → 0x01`, инвариант `SMC_REUSE_MODE=3` (`ASTRA_IMPLEMENTATION.md` §3, `ASTRA_AUDIT.md` §4)

- **Спецификации в репозитории**: добавлены `ASTRA_AUDIT.md` и `ASTRA_IMPLEMENTATION.md` (`perf_log.csv` оставлен неотслеживаемым).
- **Шаг 2A — ABI Mailbox v4 (`me_mbox.h`, `me/main.c`, `me_host.h`, `me_host.c`, `merend.d.inc.c`)**:
  - `ME_MBOX_VERSION` поднят с `3` до `4` с сохранением всех смещений v3.
  - В конец `me_mbox` добавлены `render_ok_seq` и `render_error` с перечислением `ME_ERR_NONE/DESC/FLAGS/INPUT/OUTPUT/SCALE2X/WORK`.
  - Добавлены статические проверки `sizeof(me_render_desc) <= 128` и `sizeof(me_mbox) <= 128`.
  - Рукопожатие `me_host.c` отклоняет несовпадающий/старый PRX до обращения к новым полям v4; в `me_post()` добавлен `sync` перед записью `cmd_seq`; добавлены `me_host_cmd_seq()`, `me_host_render_ok()` и `me_host_render_error()`.
  - Heap fallback для `g_mer_desc` в `merend.d.inc.c` выделяет полные 128 B с выравниванием 64 B.
- **Шаг 2B — Invalidate-before-read, snapshot, валидация и безопасный коммит stage (`me_render_glue.cc`, `mer_commit.h`, `merend.b.inc.c`, `merend.c.inc.c`, `merend.d.inc.c`, `display.c.inc.c`)**:
  - В `me_render_run()`: проверка ненулевого выровненного `addr = mb->arg0 & ~0x40000000u`, затем `me_inv(addr, sizeof(me_render_desc))` + `sync` строго до чтения любых полей, затем явное копирование в локальный не-`volatile` `me_render_local d`.
  - Дизассемблер `psp-objdump` (`me_render_glue.o`) подтверждает: `cache 0x19` по обеим 64-байтным линиям дескриптора и `sync` выполняются до первого `lw` из `a2`; после загрузки 17 полей указатель `a2` немедленно перезаписывается.
  - Строгая валидация всех 5 путей (`ME 1x`, `ME sharp only`, `ME sharp + rewind 1x`, `GE → ME sharp 0x81` и `color preview` с `scale2x_magic == 0`); отказ по неизвестному ядру, неверным флагам, невыровненным указателям, перекрытию буферов `FROM_OUT`, пустым входам и малой рабочей области через единый `me_render_refuse(mb, seq, err)`.
  - При успехе (после writeback + `sync`) выставляются `render_error = ME_ERR_NONE` и `render_ok_seq = seq`.
  - На хосте сборка `g_mer_desc` (включая `FROM_OUT`) объединена в один writeback + `sync`; флаги `g_mer_stage_1x_valid`/`2x_valid` при `post` сбрасываются и выставляются только в обоих путях retirement (`me_rend_retire_if_idle()` и `me_rend_frame()`) через общий заголовок `psp/mer_commit.h` (`mer_commit_check()`) после подтверждения `done_seq == seq && render_ok_seq == seq && refused_seq != seq`.
  - Для попадания в slack `fe_common` без сдвига пинов холодный `me_rend_redraw` вынесен в `.text.fe_cold2`.
- **Шаг 2C — Инвариант записи `SMC_REUSE_MODE=3` (`gpsp/cpu_threaded.c`)**:
  - В `smc_reuse_window()` для режима 3 (`(smc_reuse_mode_w & 0xFF) == 3`) `smc_reuse_rec_on` и `smc_reuse_find_on` зафиксированы в `1`, чтобы `smc_reuse_log_site()` не отключался посреди блока.
  - В `smc_reuse_commit()` запоминается `rec_was_on = smc_reuse_rec_on` до `smc_reuse_window()`, и коммит отказывается записывать любой блок, если журнал сайтов был выключен во время генерации тела (либо после вызова окна).
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: обновлён до `stage5.2-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.2-1fbd438`).

Тесты (Docker `gcc:13`):
- `test_clock_gov`: `PASS`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).
- ME module twin (`mtm_driver.c`, `mtm_v4_checks()`): `PASS` (все 13 кейсов: `0x00→0x01`, `0x01→0x81`, `0x81→0x01`, `0x01→0x00`, rewind 1x+2x, color preview при `scale2x_magic == 0`, отказы: unknown kernel, misaligned `scale2x_out`, null input, bad work size, flags without magic, misaligned desc, overlapping `FROM_OUT`, с проверкой `render_ok_seq`/`refused_seq`/`render_error`).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена; `layout_lock.py write release` обновил 1 не-пин запись: `at pace_frame` `0x09c4 -> 0x08a4`; `size frame_loop` остался `22596`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ в EBOOT и ME PRX, `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 712 476 B (образ 13 384 076 B, floor 4 194 304 B).
- В ELF проверена строка `stage5.2-1fbd438`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `5e2d1ed38cbf8f49da9af86195a08a3294b87c310819600fda35210ac8643200` |
| `gbadhoc_me.prx` | 157 082 | `2d37a778ded20ce469fe8c525bae91d17382f5ee0b47377626396c26b479a7cc` |
| `gpsp_adhoc.elf` | 7 749 936 | md5 `e21e3e4bfad35f04c3f91e9b2b9714e7` |

### Шаг 5.3 — Поставка 3: Eco 1-of-2 pacing, предиктивный probe governor, фикс DFR 299 MHz и низкочастотный ME idle polling (`ASTRA_IMPLEMENTATION.md` §1.2, §4–7)

- **Шаг 3A + 3B — Политика Eco 1-of-2 без поломки FF (`eco_policy.h`, `loop.inc.c`, `merend.d.inc.c`, `pacing.a.inc.c`, `misc.c.inc.c`, `session.inc.c`, `display.a.inc.c`)**:
  - Добавлен чистый заголовок `gpsp/psp/eco_policy.h` (`eco_state_t`, `eco_reset()`, `eco_advance_after_frame()`, `eco_skip_no_wait()`, `eco_skip_reblit()`, `eco_cpu_skip_blit()`), подключённый и в production frontend, и в host-модели (`test_ff_pipeline.c`, `test_lowlat_policy.c` с `g_eco.active = 0` по умолчанию).
  - `g_eco.active` включается только для одиночного GBA в `PCFG_CLOCK_ECO` вне FF/link/rewind.
  - Переключение фазы `g_eco.phase ^= 1u` выполняется строго после подтверждённого завершения гостевого кадра (`fc_adv == 1`), никогда при `wake_service()`, `rfu_gate`, паузе или rewind. Сброс в `DRAW` с `fresh_required = 1` на загрузке ROM, смене режима, выходе из FF, входе в меню, `state_load`, `reset` и `resume`.
  - В `me_rend_frame()`: при `eco_skip_no_wait()` и занятом ME — немедленный `goto present` без 9-мс ожидания и без ложных `g_mer_miss` / `merend_tel.drops` (если ME уже свободен — штатный retirement).
  - В `me_rend_present()` и CPU fallback `plat_video_frame()`: пропуск повторного блита при отсутствии нового кадра (`!g_eco.fresh_required`), при сохранении FF 3x `blits == 2`.
  - В `mer_lowlat_active()`: подавлено динамическое переключение tier 1 при `g_eco.active` для ровного ритма 1-of-2.
- **Шаг 3C — Предиктивный probe governor и фикс `299 < 300` DFR (`clock_gov.h`, `display.a.inc.c`, `pacing.d.inc.c`, `loop.inc.c`)**:
  - Полностью переработан `gpsp/psp/clock_gov.h`: реальные бюджеты `GOV_VB_US = 16683`, `GOV_PAIR_US = 33366`, `GOV_DOWN_PCT = 84%`, `GOV_HIGH_PCT = 94%`, `GOV_TARGET_PCT = 88%`, `GOV_DOWN_WINDOWS = 3` (~0.75 с), `GOV_PROBE_US = 1000000` (1.0 с probe), `GOV_ME_GAP_MAX_US = 750`.
  - Удалены старые шумные правила (`drawn < frames`, `pace_slow < 57`, `max(busy, 16500)`, `COOL_N = 12`).
  - Понижение на 1 ступень после 3 хороших окон с учётом прогноза Main (чистый 32-битный `gov_predict_us()`), ME (с защитой от окна неопределённости `me_hi - me_lo > 750 us`) и `audio_safe`, с переходом в 1-секундный `PROBE`; при успехе фиксируется `safe_idx = idx; failed_probes = 0;`, при промахе — мгновенный откат к `safe_idx` и экспоненциальный backoff (1/2/4/8 с; сброс после 12 очень лёгких окон).
  - Повышение: пропорциональный прыжок по `ceil(cur * obs / (0.88 * budget))`, аварийные `333 МГц` при `audio_underruns` / повторных пропусках и при `ff_active || link_active`.
  - Исправлен баг `299 < 300` в `pacing.d.inc.c`: добавлен `psp_dfr_refresh_clock()` на базе `psp_clock_is_low_for_dfr(actual)` (`actual > 0 && actual < 300 && !psp_clock_near(actual, 300)`), вызываемый сразу после `psp_clock_apply()`, `psp_clock_auto_apply()` и каждые 64 кадра.
  - В `psp_clock_auto_apply()`: проверка кода возврата `scePowerSetClockFrequency`, чтение `actual` CPU и `bus`, синхронизация `g_gov.idx` только по подтверждённой частоте и `g_gov.held = 1` только при устойчивом отказе CFW.
- **Шаг 3D — Адаптивный низкочастотный ME idle polling (`me_mbox.h`, `me/main.c`, `me_host.h`, `me_host.c`, `display.a.inc.c`)**:
  - В `me_mbox` добавлено поле `volatile unsigned int idle_spin;` (всего 96 B `<= 128 B`, static assert).
  - `me_idle_spin_for_mhz(mhz) = clamp((mhz * 100) / 14, 384, 1184)` (512 по умолчанию при `0`), пишется хостом **до** снижения частоты и **после** повышения; ME кэширует значение в локальной переменной (обновляя на командах и раз в `ME_HB_EVERY`), удерживая задержку пробуждения `<= 100 us` даже на 75–133 МГц.
- **Укладка в `layout.lock` без сдвига пинов**: 32-битный быстрый путь в `gov_predict_us()`, `optimize("Os")` для холодных функций и перенос `clock_gov_step_cold` / `psp_clock_apply` / `me_rend_redraw` в `.text.fe_cold2` с балансировкой `psp_clock_auto_apply` / `perf_log_session` / `perf_session_reset` в `.text.sorted.fe_perf`.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: обновлён до `stage5.3-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.3-6a9ea26`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (обновлён): `PASS` (3-window scale-down, 1000 ms probe commit, rollback + 1/2/4/8s backoff, Eco pair, ME uncertainty gap, proportional jump up, emergency 333 MHz, FF/link overrides, `psp_clock_is_low_for_dfr(299)`, `me_idle_spin_for_mhz`, `eco_policy.h`).
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).
- ME module twin (`mtm_v4_checks()`): `PASS` (все 13 кейсов).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена; slack: `fe_head=100`, `fe_common=68`, `fe_tail=0`, `core=0`, `ro=182`; `layout_lock.py write release` обновил 3 не-пин записи: `size frame_loop` `22596 -> 23160`, `at pace_frame` `0x08a4 -> 0x08cc`, `at exit_cb` `0x12d0 -> 0x1374`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ в EBOOT и ME PRX, `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 712 476 B (образ 13 384 076 B, floor 4 194 304 B).
- В ELF проверена строка `stage5.3-6a9ea26`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `383cd224e2eca9473e80940e9326bbab696cd66853e3a0c9a09ed6108d134734` |
| `gbadhoc_me.prx` | 157 226 | `876723f27e71700e2d36ff72b2bfcca9bf26fe1396909ce4b5a179550fd47fa0` |
| `gpsp_adhoc.elf` | 7 760 148 | md5 `22b4dbb45ffc1e7dfeb549b8af0f8c47` |

### Шаг 5.4 — Поставка 4: устранение доказанно пустого `stacked + merge_blend` в `render_w_effects()` (`ASTRA_IMPLEMENTATION.md` §8.2–8.5, §9.3)

- **`me_alpha_proven_noop()` (`gpsp/video.cc`)**:
  - Единственная таблица `active_layers[]` перенесена выше `render_w_effects()` (новый extract-регион `me:alpha_noop`); вторая копия семантики режимов не создавалась.
  - Чистый helper возвращает `true` только если: нет полупрозрачного OBJ (`obj_blend`), режим 0–2, и либо `EVA >= 16 && EVB == 0`, либо среди реально видимых слоёв (`DISPCNT`, `active_layers[mode]`, оконная маска `enable_flags & 0x1F`) нет first target, либо нет возможного second target (`visible | 0x20` — backdrop остаётся возможной подложкой).
  - Внутри `case COL_EFFECT_BLEND` под `#ifdef ME_PRX_BUILD`: при доказанном no-op сразу выполняется `renderers->fullcolor(start, end, scanline, enable_flags); return;`, минуя `tmp_buf[240]`, `renderers->stacked()` и `merge_blend()`.
  - Brighten/darken, `obj_blend == true` (ST OBJ), `render_affine_background`, `render_scanline_text_fast`, `render_object` и шаблоны `merge_blend` не изменены.
- **Размер `video.o` (ME, `-Os`, `psp-size`)**: `.text` `120 182 -> 120 294` B (**+112 B**, предел +128). Шаблоны не размножались; `gbadhoc_me.prx` `157 226 -> 157 362` B.
- **Новый host-тест (`gpsp/tools/test_me_alpha_noop.cc`, `gpsp/tools/tests/test_me_alpha_noop.py`)**: извлекает `me:alpha_noop` и проверяет матрицу EVA {0,1,15,16,17,31} × EVB {0,1,8,16,31} для режимов 0–2, консервативный отказ для режимов 3–5, Mario Kart `BLDCNT=0x2C42`, BG3-first в Mode 1, отключение слоя через DISPCNT и окно, backdrop как second target и как единственный first target, OBJ window и ST OBJ.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: обновлён до `stage5.4-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.4-d547f5b`).

Тесты (Docker `gcc:13`):
- `test_me_alpha_noop`: `ok`.
- `test_clock_gov`: `PASS`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- ME module twin (`mtm_v4_checks()`): `PASS` (0 bad).
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена; slack: `fe_head=100`, `fe_common=68`, `fe_tail=0`, `core=0`, `ro=182`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных предупреждений `mips_stub.S: .space repeat count is zero` от binutils), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 712 476 B (образ 13 384 076 B, floor 4 194 304 B).
- В ELF проверена строка `stage5.4-d547f5b`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `bd6d47019767631e3f40387e06384b4e5872e32abb9754f97abffa5302d06665` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 760 148 | md5 `8654dd6bf51b56fec486293cecd0227d` |

### Шаг 5.5 — Поставка 5: ложные 333 MHz в Eco/Performance и вертикальная телеметрия в боковой панели

`perf_log_v2.csv` с реальной PSP Street показал Eco на ~300–315 MHz против ~269–298 MHz в Performance. Обе причины ниже подтверждаются кодом.

- **DFR выключен в Eco (`pacing.d.inc.c`, `display.a.inc.c`)**:
  - `dfr_defer()` больше не взводится при `g_eco.active`: в Eco 1-of-2 каждый второй кадр намеренно показывает ту же картинку, и `dfr_present()` считал это `dfr_late`, после чего governor уходил на 333 MHz.
  - `psp_clock_auto_apply()` вызывает `psp_dfr_refresh_clock()` и в ветке «частота уже равна цели», поэтому `g_dfr_slow` не может оставаться устаревшим до 64 циклов после смены частоты (успешная и неуспешная установка уже обновляли его).
- **Монотонный счётчик промахов (`clock_gov.h`, `loop.inc.c`)**:
  - `lat_census()` каждые 600 кадров обнуляет `ll_miss_me`, `ll_miss_ge`, `dfr_late`; вычитание `cur_miss - prev_miss` давало ~4 млрд и аварийный прыжок на 333 MHz и в Performance, и в Eco.
  - Добавлены чистые `clock_gov_miss_t`, `clock_gov_count_delta()` (счётчик, ставший меньше, считается сброшенным: дельта = текущее значение) и `clock_gov_miss_sample()`. `in.deadline_misses` читается только из монотонного `g_gov_miss.total`; `prev_miss` переустанавливается на разрывах/`clock_gov_win_reset()`.
  - Учитываются только реальные промахи: `ll_miss_me`, `ll_miss_ge`, `dfr_late` при `!g_eco.active`, `merend_tel.drops` при `!g_eco.active && !g_ff_uncapped && !g_ff_mult && !g_pcfg.bench_mode`.
  - `g_gov_miss` размещён в `.sbss`, а выборка вынесена в холодную `gov_miss_sample()` в `.text.unlikely` (заполняет разрыв перед пином `frame_loop`, не двигая пины).
- **ME на кадр в Eco (`loop.inc.c`, `clock_gov.h`)**:
  - `clock_gov_me_divisor(frames, drawn, eco)` делит `me_lower_us`/`me_upper_us` на `drawn` в Eco и на `frames` в Performance, поэтому `obs_me` сравнивается с `GOV_PAIR_US` (33 366 us) как реальное время одного рендера ME.
- **`frame_loop`**: `layout_lock.py write release` перезаписал только не-пиновое значение `size frame_loop` `23160 -> 23156`; ни один пин не сдвинулся, страница не потрачена.

- **Мини-шрифт и парсер (`batt_osd.h`)**:
  - Добавлены глифы `'C'`, `'M'`, `'G'` (5x7). Они лежат в `.text.fe_cold_ro`, а не в `.rodata`: иначе таблица сдвигала бы якорь `netpacket_iface` на 64-байтовый шаг.
  - `batt_perf_lines()` разбирает `"%u.%u (%u.%u) %uMHz C%u%% M%u%% G%u%%"` в 5 строк: `"60F"`/`"60/30"` (округление), `"266M"`, `"C61%"`, `"M74%"`, `"G12%"`; 100% печатается как `C100`/`M100`/`G100`. Каждая строка проверяется на `<= 28 px`. Старый `batt_fps_compact()` для `"60(60) fps"` сохранён.
- **Боковая панель (`osd_psp.c`)**:
  - `osd_side_batt()` перенесена в `.text.unlikely.osdbatt` (разрыв перед `frame_loop`), поэтому рост панели не двигает пины.
  - При `g_pcfg.batt_osd != 0`, `bar >= 32`, `!g_pcfg.bench_mode` и успешном разборе телеметрии рисуется вертикальная колонка: сверху батарея, затем FPS/MHz/C/M/G для верхних углов; для нижних углов телеметрия сверху, батарея прижата к нижнему краю. Ширина пластины — максимум по строкам, промежутки 3 px.
  - `osd_draw_body()` больше не вызывает `osd_side_batt()` второй раз (раньше пластина и прямоугольники рисовались дважды за кадр). `osd_draw()` и `OSD_PAD_WORDS` не изменены.
  - Без телеметрии (bench mode, stretch, `batt_osd == 0`) поведение прежнее.
- **Новый host-тест `test_batt_osd.c`**: Performance/Eco/100%-строки, клампинг, проверка `batt_mini_w() <= 28` и `batt_osd_x(36, w)`, глифы C/M/G, совместимость `batt_fps_compact()`.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: `stage5.5-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.5-025825d`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (обновлён): `PASS` (Eco плавно 222 -> 166 -> 133 MHz без 333-спайков, сброс счётчиков `pacing_tel` не даёт underflow, дивизор ME на кадр).
- `test_batt_osd` (новый): `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена; slack: `fe_head=104`, `fe_common=656`, `fe_tail=0`, `core=0`, `ro=2590`, `frame_loop=2784`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 712 476 B (образ 13 384 076 B, floor 4 194 304 B).
- `gbadhoc_me.prx` **побайтно идентичен** сборке 5.4 (`26433c36…b0f946`): код ME не менялся.
- В ELF проверена строка `stage5.5-025825d`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `7844038013ae119f50cc1cbc841981741c7566936123495fbb5da8b15a9d09ea` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 765 488 | md5 `d9cc006131d2afd7001f1cb2cc335cbb` |

### Шаг 5.6 — Поставка 6: умный governor против ME-wait/FPS-провалов, осторожный вход в 75/100 MHz, телеметрия статтеров и причин

Три проблемы из `perf_log_v2.csv` (сессии `stage5.5-025825d`):

- **Слепота Performance к `me_wait_us` и реальному FPS.** В Mario Kart (`clock_mode=1`, t=117..210 s) при `mhz=222..265`, `emu_fps=48..58`, `me_wait_us=3.3..5.7 ms`, `me_lower=0.15 ms`, `me_upper=17..20 ms` разрыв ME > 750 us делал `me_reliable=0`, поэтому governor не видел ни `me_hi_us`, ни ожидания ME, ни `wall_frame_us ~19–20 ms`, и даже пытался снижать частоту. То же в Metroid Fusion Performance (`mhz=132`, `fps=52/52`, `me_wait=6.0 ms`).
- **Стуттеры Eco из-за провала в 75–100 MHz.** Metroid Fusion Eco: `max_frame_us=37.2/85.2 ms`; Mario Kart Eco: 57.0/30.1 ms; Golden Sun Eco: 30..73 ms. Средний `main_us` за 250 ms не видит пиков, а порог 84% слишком мягок для 75/100 MHz.
- **Ложный 333 MHz сразу после выхода из паузы** (Driv3r): первое окно после паузы не переякоривалось.

- **Расширенный вход governor (`clock_gov.h`)**:
  - В `clock_gov_input_t` добавлены `me_wait_us` (среднее ожидание ME на кадр) и `max_frame_us` (пик wall-frametime окна 250 ms, отдельно от 1-секундного `g_perf_max_frame_us`); в `clock_gov_t` — `last_reason` с `GOV_RSN_*`.
  - `wall_frame_us = elapsed_us / frames`; `obs_wait = eco ? me_wait_us*2 : me_wait_us`; `obs_total = obs_main + obs_wait`; `obs_crit = max(obs_total, obs_me)`.
  - Немедленный подъём: `wall_frame_us > 17 800` (`UP_FPS`), `me_wait_us >= 2500` или `obs_total > budget` (`UP_WAIT`), ME-stall (`me_wait >= 1500` Performance / `2500` Eco) входит в `high_load`, `obs_total > high_limit` тоже. При `wall_frame_us > GOV_VB_US` требуемая частота дополнительно считается от wall-времени к `GOV_VB_US*88%` и берётся максимум — Mario Kart с 49 FPS на 222 MHz прыгает сразу на 300/333.
  - Снижение с учётом пиков: блокируется при `me_wait_us >= 800` или `wall_frame_us > 17 100`. Обычные ступени (`cand >= 133`): порог 84%, `peak_limit` 24 000 us Eco / 19 500 us Performance, 3 окна. Глубокие (`cand < 133`, т.е. 100/75): порог 65%, `peak_limit` 20 000/17 500 us, 6 окон (1.5 s). Проверяются `pred_total`, `pred_me` и `gov_predict_us(max_frame_us)`. Лестница из 8 ступеней не запрещена.
  - `gov_predict_us()` оставлен 32-битным: все входы (время < 1 s × частота <= 333) заведомо ниже 2^32.
- **Чистое переякоривание (`loop.inc.c`, `pacing.a.inc.c`)**: `gov_reanchor()` вызывается из `perf_mark_discont()`; сначала `gov_miss_sample()`, затем `prev_miss`/`prev_au` берутся из текущих счётчиков, `g_gov_snap.valid=0`, `g_gov_max_frame_us=0`.
- **Размещение без сдвига пинов**: `clock_gov_window_tick()` перенесён в `.text.unlikely` (разрыв перед `frame_loop`), `perf_frame_note()` вынесен из дважды встроенного `perf_core_finish()` в холодную `.text.fe_cold2`.

- **Телеметрия (`perf_store.h`, `perf_store.c`, `loop.inc.c`)**:
  - `perf_row_t` 108 -> 112 B (`<= 128`): `stut_20`, `stut_34`, `gov_reason` (+ чистый `pad[1]`).
  - `stut_20`/`stut_34` считают кадры с wall-frametime > 20 000/34 000 us в 1-секундном CSV-окне; `gov_reason` — `g_gov.last_reason` на снимке. Все три обновляются там же, где `g_perf_max_frame_us` (два сравнения на кадр, без I/O).
  - CSV: в конец строки добавлены `stut_20,stut_34,gov_reason`, заголовок дополнен, `# session schema=3`.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: `stage5.6-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.6-2c76d23`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (обновлён): `PASS` (Mario Kart Performance `core+gu=14.4 ms`, `me_wait=4.5 ms`, `me_hi=19.8 ms`, `wall=20 ms` -> подъём до 300/333; ME-stall -> подъём; ультра-лёгкий Eco доходит до 100 и 75 MHz; шипастый Eco держится на 133; `sizeof(perf_row_t) <= 128`).
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся; slack: `fe_head=736`, `fe_common=652`, `fe_tail=0`, `core=0`, `ro=2238`, `frame_loop=1976`). `layout_lock.py write release` перезаписал только не-пиновые `size frame_loop` `23156 -> 23188` и `at pace_frame` `0x08cc -> 0x08d0`.
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B): на одну 8 KiB страницу меньше из-за роста RAM ring на 2 KiB (`perf_row_t` +4 B × 512) и выравнивания `.bss`; это не потраченная pin-страница.
- `gbadhoc_me.prx` **побайтно идентичен** сборке 5.5 (`26433c36…b0f946`): код ME не менялся.
- В ELF проверена строка `stage5.6-2c76d23`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `7612d8590366df1db20dec4614cb56802a1dcb8d2bc12d8d8b71f2ebe815072a` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 768 124 | md5 `22eca6dbcdc4f6087743d5368ad44e09` |

### Шаг 5.7 — Поставка 7: разрыв цикла «переключение частоты -> стуттер -> возврат на 333 MHz»

`perf_log_v2.csv` (schema=3, `stage5.6-2c76d23`) показал: в Performance статтеров уже нет (`stut_20=0`, `stut_34=0`), но на PSP Street каждый вызов `scePowerSetClockFrequency()` блокирует основной CPU на ~150–250 ms (9–15 кадров). В Eco после шага вниз (`rsn=1`, 266->222) терялось ~9 кадров, а следующее окно считало этот простой как перегрузку и с `rsn=6` (`UP_AUDIO`) возвращало 333 MHz, вызывая второе такое же замирание. Причина: `g_gov_snap` сохранялся до вызова `psp_clock_auto_apply()`, поэтому замирание PLL попадало в следующее решение, а осушённое аудио-кольцо выглядело как underrun.

- **Возврат факта переключения (`display.a.inc.c`)**: `psp_clock_auto_apply()` теперь возвращает `int`: `1`, если `scePowerSetClockFrequency()` действительно вызывался, `0` при `g_gov.held` или совпадении частоты.
- **Переякоривание после переключения и grace (`loop.inc.c`)**:
  - При возврате `1` вызывается `gov_after_switch()`: `gov_reanchor()` уже после возврата PLL-вызова (то есть время замирания, пропущенные vblank и underrun не попадают в следующее решение), затем `switch_grace_until_us = now + 750 000` (сравнение через `gov_time_reached()`).
  - В течение grace `in.audio_underruns` подавляется, `prev_au` остаётся равным текущему счётчику: аудио-кольцу дают время наполниться и не прыгают на 333 MHz из-за собственного переключения.
  - Сразу после переключения `g_vc_target = sceDisplayGetVcount()` (обычная игра, не link/FF), чтобы цикл не догонял 10–15 потерянных vblank.
- **Один шаг вниз вместо серии (`clock_gov.h`)**:
  - `GOV_DOWN_WINDOWS` 3 -> **20** (5.0 s), `GOV_DEEP_DOWN_WINDOWS` 6 -> **32** (8.0 s), `GOV_DOWN_PCT` 84 -> **80**, probe-подтверждение 2.0 s (`GOV_CONFIRM_US`).
  - В `clock_gov_t` добавлены `calm_crit_max_us` и `calm_peak_max_us` (максимумы за текущую спокойную серию, сбрасываются вместе с `good_windows` через `gov_calm_reset()`).
  - Когда минимум одна ступень вниз безопасна (нет `me_wait >= 800`, `wall_frame_us <= 17 100`, `audio_safe`, cooldown, пороги ступени и пика выполнены), окно засчитывается и обновляются спокойные максимумы. Через 20 окон (32 для `< 133 MHz`) сканируются все ступени ниже `idx` и выбирается **самая низкая** безопасная: один вызов `scePowerSetClockFrequency()` вместо 333->300->266->222->166.
  - Backoff после неудачного probe: база **8 s**, затем 16 s и 32 s (`GOV_BACKOFF_BASE_US`); сброс backoff по «очень лёгким» окнам удалён, иначе 3 s лёгкой сцены обходили 8-секундный cooldown.
  - Быстрый пропорциональный подъём на реальные `fps_drop`, `me_wait >= 2500`, `obs_total > budget` или реальные `audio_underruns` вне grace сохранён.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: `stage5.7-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.7-176b6eb`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (обновлён): `PASS` (один шаг 333->166 при 6 ms/10 ms Eco; пик 14 ms даёт 222; глубокие 100/75 MHz после 8 s ультра-лёгкой сцены; шипастая сцена держит 133; Mario Kart Performance по-прежнему сразу 300/333; backoff 8/16/32 s; 2 s probe).
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся; slack: `fe_head=744`, `fe_common=652`, `fe_tail=0`, `core=0`, `ro=1918`, `frame_loop=1704`). `layout_lock.py write release` перезаписал только не-пиновое `size frame_loop` `23188 -> 23192`.
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B), без новых страниц.
- `gbadhoc_me.prx` **побайтно идентичен** сборке 5.6 (`26433c36…b0f946`): код ME не менялся.
- В ELF проверена строка `stage5.7-176b6eb`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `a981eee9718358df1de688b5b810fed6161778577d714660257de743f2571687` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 769 440 | md5 `d0c830e27c5ad5ec1520a2486af6ae6a` |

### Шаг 5.8 — Поставка 8: границы окон Eco, двухуровневый FPS-триггер и 10-секундный hold

По `perf_log_v2.csv` (Stage 5.7): в Eco окно 250 ms могло начаться после skip-кадра и закончиться на draw-кадре, то есть содержать лишнюю половину пары. Тогда `250 100 us / 14 = 17 864 us` превышало старый `GOV_FPS_DROP_US = 17 800` и давало 12 ложных `GOV_RSN_UP_FPS` (`222 -> 300`) за 110 s гладкого Mario Kart (`max_frame = 15–16 ms`, 0 статтеров); `262 900 / 15 = 17 527 us` превышало `GOV_STEADY_US = 17 100` и постоянно сбрасывало `good_windows` в Metroid Fusion Eco (<47% нагрузки). После подъёма вне probe `retry_after_us` оставался `0`, поэтому через 5 s снова разрешалось снижение — и цикл повторялся.

- **Порог и hold (`clock_gov.h`)**:
  - `GOV_FPS_DROP_US` 17 800 -> **18 200** (~54.9 FPS), добавлен `GOV_FPS_SEVERE_US = 20 000` (~50.0 FPS), `GOV_STEADY_US` 17 100 -> **17 500** (~57.1 FPS), `GOV_UP_HOLD_US = 10 000 000`.
  - В `clock_gov_t` добавлено `fps_drop_windows` (сбрасывается в `clock_gov_reset()`, при ff/link override и после подъёма).
  - `fps_mild = wall_frame_us > 18 200`, `fps_severe = wall_frame_us > 20 000`; `fps_drop = fps_severe || (fps_drop_windows >= 2)`. Подтверждение probe блокируется уже при `fps_mild`.
  - Любой подъём вне probe (включая audio/`deadline_misses >= 2`) ставит `retry_after_us = now + 10 s`; экспоненциальный backoff неудачного probe (`8/16/32 s`) не изменён.
- **Выравнивание окон Eco по draw-кадрам (`loop.inc.c`, только `clock_gov_window_tick()`)**:
  - В `g_gov_aux` добавлен `last_draw_done`; `is_draw` вычисляется до его обновления, `last_draw_done` синхронизируется и в `gov_reanchor()`.
  - Первое окно не якорится на skip-кадре; окно, перешедшее 250 ms на skip-кадре, закрывается на следующем draw-кадре (если `el < 350 ms`), так что `in.frames` кратен паре, а `wall_frame_us` не имеет фазового смещения.
- **`PERF_TAG` (`gpsp/tools/build.sh`)**: `stage5.8-$(git rev-parse --short HEAD ...)` (в ELF: `stage5.8-23de969`).

Тесты (Docker `gcc:13`):
- `test_clock_gov` (обновлён): `PASS` (граничный 17 857 us не даёт `UP_FPS`; один мягкий 18 500 us кадр держит, два подряд дают `UP_FPS`; одиночный 20 500 us — сразу `UP_FPS`; 10 s hold после подъёма не даёт снижения через 5 s; спокойный Eco-профиль Metroid (222 MHz, `main=7800`, `wall=17300`, `max=11000`, честный ME) уходит `222 -> 166` одним переключением за 5 s).
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, **0 отличий без правок lock**; ни один пин не сдвинулся; slack: `fe_head=744`, `fe_common=652`, `fe_tail=0`, `core=0`, `ro=1790`, `frame_loop=1476`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B), без новых страниц.
- `gbadhoc_me.prx` **побайтно идентичен** сборке 5.7 (`26433c36…b0f946`): код ME не менялся.
- В ELF проверена строка `stage5.8-23de969`.

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `316de879fa92c31e72b1f07b4befff1de161fbbadc4204f2e0a68e4bcf45c28f` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 770 136 | md5 `9da03650572f2670a773f29a239f3ffc` |

### Шаг 6.1a (откат) + Renderer: кэш атласа GE без выигрыша

- **A/B на реальной PSP Street**: Stage 6.1 (`6e37a89`) не дал ускорения: `ge_bld` в Metroid Fusion остался 3.30 ms против 3.11 ms, в Pokémon Emerald 4.20 ms против 4.25 ms. Коммит откачен целиком (`git revert 6e37a89`): `gba_memory.c`, `video_me_log.h`, `merend.d.inc.c`, `merend.c.inc.c`, `video_psp.c`, `video_psp.h`, `run_host_tests.py`, `test_ff_pipeline.c`, `layout.lock`, `build.sh` вернулись к Stage 5.8 (`77f09d7`), `ge_atlas_cache.h` и `test_ge_atlas.c` удалены.
- **Ключ `ge_ppu` (`config_psp.h`, `config_psp.c`)**: `int ge_ppu` (0/1, по умолчанию 1), читается и пишется рядом с `me_dirty`. Блок `vid_ge_ppu_render_mode4()` в `merend.d.inc.c` выполняется только при `g_pcfg.ge_ppu`, поэтому выключение действует со следующего кадра.
- **Settings -> System -> Renderer (`ui_psp.c`)**: строка циклически переключает
  - `Auto` (`me_mode=1, ge_ppu=1`),
  - `ME only` (`me_mode=1, ge_ppu=0`),
  - `CPU` (`me_mode=0, ge_ppu=0`).
  `ge_ppu` применяется сразу; `me_mode` читается при запуске, поэтому его смена (ME <-> CPU) применяется при следующем запуске, как `Menu style`. Строка `Renderer` и её значения/подсказка лежат в `.text.ui_tables`, а не в `.rodata`; ключ `ge_ppu` — в `.text.fe_cold_ro`.
- **Layout**: пины не сдвинулись, страница не потрачена. Переписаны только не-пиновые якоря `pace_frame` (`0x08d0 -> 0x08e0`, +16 B кода гейта) и `netpacket_iface` (`0x0d28 -> 0x0d38`): размеры `.rodata` изменённых объектов (`ui_psp.o`, `config_psp.o`, `main_psp.o`) не изменились; +16 B даёт слияние суффиксов строки `PERF_TAG` с другим хешем коммита, которое `LAYOUT-PINNING.md` описывает явно.
- **`PERF_TAG`**: остаётся `stage5.8-...` (ELF: `stage5.8-6e37a89`).

Тесты (Docker `gcc:13`):
- `test_clock_gov`: `PASS`.
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_ge_ppu`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся, страница не потрачена).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B).
- `gbadhoc_me.prx` **побайтно идентичен** (`26433c36…b0f946`).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `9a78b8866263b0fc237d5cca2ff4fdb751bb397f4755bbfbc2630e088725c3a6` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 770 956 | md5 `8304f377c5bc37aff716b74c82d2415f` |

### Шаг 6.2 — Scissor/clear в GE PPU, Mode 1/2 и перекрывающиеся blended OBJ

Golden Sun (Ragnarok): комета мигала, а при прокрутке нижнего окна сообщений старые две строки текста просвечивали под новыми. На PSP Street воспроизводилось только с `ge_ppu=1`; `ME only` и `CPU` были чистыми.

- **Протухший scissor (`video_psp.c`)**:
  - `ge_ppu_fill_rect()` и `ge_ppu_fade()` теперь выставляют `sceGuScissor()` по своему `ge_clip` перед рисованием. Раньше после BG/affine-прохода оставался scissor предыдущей полосы или оконного прямоугольника, и backdrop/fade полностью отсекались на `b >= 1` / `w >= 1`, оставляя в текстуре старые пиксели (отсюда наложение текста и мигание).
  - `ge_ppu_bm_draw()` в ветке `!plan->bm_affine` тоже ставит scissor, включает `GU_BLEND` с `eva_col`/`evb_col` при `blend`, рисует `ge_ppu_bm_quad()` и выключает blend.
  - В цикле Mode 4 по прямоугольникам окон `r_blend_obj = (wm & 0x20) && blend_obj` передаётся в оба `ge_ppu_obj_pass()` вместо глобального `blend_obj`.
- **Mode 1/2 (`ge_ppu.h`)**:
  - `plan->bg_mask` маскируется `valid_bg` (Mode 1: `0x07`, Mode 2: `0x0C`, иначе `0x0F`). Посрочные проверки `DISPCNT`, `BGxCNT` и `MOSAIC` идут только по битам из `plan->bg_mask`; смена `BG3CNT` в Mode 1 больше не отказывает кадр.
- **2nd-target OBJ (`ge_ppu.h`)**:
  - Согласование 2nd-target бита всех включённых BG и backdrop теперь применяется ко всем tile-режимам (`mode <= 2`), а не только к Mode 0.
  - Для bitmap-режимов BG2 (`(b0 >> 10) & 1`) и backdrop (`(b0 >> 13) & 1`) должны совпадать; `st_blend` равен их общему значению (оба 0 — OBJ просто не смешивается).
- **Перекрывающиеся blended OBJ (`ge_ppu.h`)**:
  - Если OBJ участвует в смешивании (`obj_blend_all` или ST OBJ при `st_blend`), проверяются все пары видимых OBJ по `ge_ppu_obj_rect()`. При пересечении кадр отказывается (`GE_WHY_BLD`) и его рисует ME, как GBA: один победивший пиксель OBJ, затем blend с BG/backdrop. Раньше GE последовательно смешивал OBJ друг в друга.
- **`test_ge_ppu.c`**: добавлены проверки маски Mode 1 BG3 / Mode 2 BG0-1 и порядка слоёв, согласования 2nd-target в Mode 1 и Mode 4 (1/1 и 0/0), отказа при перекрытии двух ST OBJ, ST поверх обычного OBJ и двух обычных OBJ при OBJ как 1st target, а также приёма неперекрывающихся ST OBJ. Старые ожидания bitmap ST-OBJ обновлены: прежнее правило требовало бит BG2/backdrop, новое — согласие BG2 и backdrop; смена BLDCNT только на строке 0 теперь режет окно на строке 1.
- **`PERF_TAG`**: `stage6.2-...` (в ELF: `stage6.2-ab615d2`).

Тесты (Docker `gcc:13`):
- `test_ge_ppu`: `ok`.
- `test_clock_gov`: `PASS`.
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, **0 отличий без правок lock**; ни один пин не сдвинулся, страница не потрачена; slack: `fe_head=744`, `fe_common=308`, `fe_tail=0`, `core=0`, `ro=1278`, `frame_loop=1476`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B).
- `gbadhoc_me.prx` **побайтно идентичен** (`26433c36…b0f946`).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `924946abdc3db7fb5c092e5e8ef5c1508e0538a5f9f120e21fff364905b89b08` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 771 892 | md5 `26d2ecf7d15594965d861f8d9d7c0039` |

### Шаг 6.3 — Affine OBJ clipping, y0 affine BG, ST OBJ + fade, порядок flush scratch

После 6.2 текст Golden Sun больше не накладывался, но комета Ragnarok всё ещё мигала в `Renderer=Auto` (0% в `ME only`). В боях Mode 1 с 4–5 affine OBJ (`ge_nobj=5, ge_aff=5`) кадры чередовались между GE и ME.

- **Клиппинг affine OBJ (`ge_ppu.h`, `video_psp.c`)**:
  - Добавлена `ge_ppu_aff_obj_poly()`: экранный прямоугольник `[x0,x1] x [y0,y1]` клипуется по границам текстуры спрайта (half-texel, как `ge_ppu_aff_poly`) с GBA-отображением вокруг центра (`cx/cy`, `rx = w*128 - pa*cx - pb*cy`, `ry = h*128 - pc*cx - pd*cy`). На выходе triangle fan (`GU_TRIANGLES`, максимум 18 вершин), все вершины неотрицательны и лежат в прямоугольнике, все UV — в пределах спрайта.
  - `ge_ppu_obj_range()` сначала считает `ax0 = max(x0,c->x0)`, `ax1 = min(x1,c->x1)` и пропускает `ax0 >= ax1`; затем рисует клипнутый fan с `ge_ppu_room(128)`, scissor по `[ax0,sy0,ax1,sy1]` и восстанавливает scissor клипа. Прежний неклипнутый `GU_TRIANGLE_STRIP | GU_TRANSFORM_2D` удалён: на GE аппаратные 12.4-координаты беззнаковые, и отрицательные углы (комета, входящая сверху или растущая при взрыве) ломали треугольник только на GE-кадрах.
- **Affine BG `y0` (`ge_ppu.h`)**: в `ge_ppu_aff_poly()` вычисляются `rx = ref_x - pb*y0`, `ry = ref_y - pd*y0`, и именно они используются в четырёх `ge_ppu_clip_half()` и в UV. Теперь `src_x = ref_x + pa*x + pb*(y-y0)`, `src_y = ref_y + pc*x + pd*(y-y0)` при любом `y0 >= 0` (раньше `pb*y0`/`pd*y0` добавлялись дважды).
- **ST OBJ + fade (`ge_ppu.h`)**: если `plan->st_obj && plan->bld.fade`, `bld_line = 0` -> `GE_WHY_BLD`; на GBA полупрозрачный OBJ перекрывает fade-режим, а GE накладывал fade и на него.
- **Порядок flush (`video_psp.c`)**: `vid_gu_flush()` вызывается до `ge_ppu_decode_objs()` при `plan->nobj > 0`: в 1x/Nearest предыдущий список ещё может читать `g_ge_ppu_scratch`.
- **`test_ge_ppu.c`**: добавлены проверки `y0 > 0` с ненулевыми `pb/pd` (вершины на `y0` дают `(ref_x + pa*x)/256`), клиппинга affine OBJ, выходящего за `x<0`/`y<0` (все вершины в пределах экрана, UV в пределах спрайта), и отказа ST OBJ под fade при приёме обычного OBJ.
- **`PERF_TAG`**: `stage6.3-...` (в ELF: `stage6.3-e3f8928`).

Тесты (Docker `gcc:13`):
- `test_ge_ppu`: `ok`.
- `test_clock_gov`: `PASS`.
- `test_batt_osd`: `ok`.
- `test_me_alpha_noop`: `ok`.
- `test_scale2x`: `PASS`.
- `run_ff_tests.py`: `PASS: ff cadence mutants 12/12 caught`.
- `test_lowlat_policy.py`: `PASS` (все 11 сценариев + 8/8 мутантов).
- `test_session_reset.py`: `PASS`.
- `ci_greps.py --rules R6`: `T11: green` (0 нарушений).

Release-сборка (закреплённый образ `pspdev/pspdev@sha256:b22811072ea0721d7f6c666a5a279b6def2b0cd95892b819d9570f8ffc4452c0`):
- `layout.lock [release] OK` (77 записей, **0 отличий без правок lock**; ни один пин не сдвинулся, страница не потрачена; slack: `fe_head=744`, `fe_common=20`, `fe_tail=0`, `core=0`, `ro=574`, `frame_loop=1476`).
- `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S: .space repeat count is zero`), `4 program headers, 3 PT_LOAD`.
- Свободная куча PSP-1000: 10 704 284 B (образ 13 392 268 B, floor 4 194 304 B).
- `gbadhoc_me.prx` **побайтно идентичен** (`26433c36…b0f946`).

| Артефакт | Размер, B | SHA256 |
|---|---:|---|
| `EBOOT.PBP` | 3 432 445 | `bbd08b9b23ed372a247ca90a6da32849158299ec0bba62fa524df498ad3c1f82` |
| `gbadhoc_me.prx` | 157 362 | `26433c368ce2902bebd290c4bd9c3f2c2bfd6dea02d2cb90033b9e15ceb0f946` |
| `gpsp_adhoc.elf` | 7 774 252 | md5 `04d446e8aba78c9c019aa8b162c5f489` |

### Шаг 6.4a — Корректность: gov_reanchor, bitmap PPU, rewind, порядок bm16

- **`gov_reanchor()` (`loop.inc.c`)**: `last_draw_done` берётся из `g_perf_drawn` (тот же счётчик, что публикует snapshot), а не из возможно устаревшего `g_perf_totals.draw_done`.
- **Bitmap BG2 identity (`ge_ppu.h`)**: `bm_affine = 0` только если матрица identity на каждой строке И reference identity: при `affine_line` — `line[y][0] == 0 && line[y][2] == (y << 8)`, иначе `affine_seed[0] == 0 && affine_seed[2] == 0`. Иначе кадр идёт через существующий affine-путь (`ge_ppu_aff_emit`). Tile-режимы не затронуты.
- **Приоритет BG2 в bitmap-режимах (`ge_ppu.h`)**: посрочное изменение `BG2CNT & 3` при включённых OBJ даёт `GE_WHY_BG_CNT` (сортировка OBJ идёт относительно BG2).
- **bm16 ownership (`video_psp.c`)**: ранний `vid_gu_flush()` теперь и при `mode == 3/5` без OBJ, чтобы конверсия `bm16` не гонялась с читающим её списком GE.
- **Rewind ME slot (`rewind.inc.c`)**: ожидание и проверка вынесены в холодную `rw_wait_stage()` (`.text.unlikely`). Слот публикуется только если ME idle И `mer_commit_check()` подтверждает `done_seq`/`render_ok_seq` без отказа; по таймауту сохраняется прежний валидный `g_rw_show`, private stage ownership не меняется.
- **`test_ge_ppu.c`**: добавлены Mode 3/4 кейсы для identity matrix + `BG2X=+8`, `BG2Y=-4`, mid-frame reference shift, чистого identity, NULL `affine_line` с ненулевым seed, и mid-frame `BG2CNT & 3` при OBJ.
- **`PERF_TAG`**: `stage6.4a-...`.

Тесты (Docker `gcc:13`): `test_ge_ppu` ok; `test_clock_gov` PASS; `test_batt_osd` ok; `test_me_alpha_noop` ok; `test_scale2x` PASS; FF 12/12; lowlat 8/8; `test_session_reset` PASS; `ci_greps R6` green; extraction anchors 73 regions, 0 errors.

Release-сборка (pinned `pspdev/pspdev@sha256:b228…52c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; ни один пин не сдвинулся; `fe_common=180`, `ro=514`; перезаписан только не-пиновый `pace_frame` `0x08e0 -> 0x0840`).
- `abi_asserts weaknm [release]: ok`; 0 предупреждений C/C++ (только 10 ассемблерных `mips_stub.S`).
- PSP-1000 heap 10 704 284 B; `gbadhoc_me.prx` побайтно идентичен (`26433c36…b0f946`).
- `EBOOT.PBP` SHA256 `ea9c2d229aadbda3bb9f90c7cabf5f50945295e9b354f53b4c0f95ba821c7b7f`; ELF md5 `888d90f1129938753e590852e48acd66`.

### Шаг 6.4b — Lite-профилирование (`schema=4`, `perf_row_t` 112 B)

Пять диагностических метрик Stage 6.4 Lite без новых файлов, без роста `perf_row_t` и без изменений ME PRX.

- **`perf_row_t` (`perf_store.h`, `perf_store.c`)**: остаётся **112 B** (`_Static_assert(sizeof == 112)`); перепрофилированы поля без читателей: `smc -> ge_atlas_us`, `dma -> ge_emit_us`, `ge_bands -> ge_room_sync_us`, `ge_aff -> me81_lower_us`, `ge_opv -> me81_upper_us`, `ge_bldc -> me81_n + latch_unknown`, `stut_20/34 -> present_vb1/2`, `ge_nobj -> present_vb3 + present_vb4plus`. Заголовок CSV обновлён, `# session schema=4`.
- **GE sub-таймеры (`video_psp.c`, `video_psp.h`)**:
  - `ge_atlas_us`: время `ge_ppu_atlas_build()` только для tile modes, с прежней обработкой `atlas_rc`.
  - `ge_room_sync_us`: длительность `sceGuSync(0,0)` в `ge_ppu_room()`, накопитель сбрасывается вместе с `g_ge_ppu_syncs` в начале списка.
  - `ge_emit_us`: от `te` перед `sceGuStart()` до существующего `t3`, минус время room-sync (с клампом).
  - `vid_ge_ppu_prof` теперь хранит монотонные суммы (`chk/dec/bld/end/atlas/emit/room_sync/sync`, `accepted`, `tile_accepted`); `perf_window_tick()` берёт unsigned-дельты и делит на дельту принятых кадров (для атласа — на tile-кадры). `ge_bld`, `ge_chk`, `ge_dec`, `ge_end` стали настоящими средними, `ge_syncs` — суммой за окно.
- **ME Sharp `0x81` (`merend.d.inc.c`, `pacing.a.inc.c`)**: после успешного `me_host_post_render()` в `g_perf_inflight` записываются `command_seq` и `sharp_only = ge_from_out`; `perf_me_idle()` учитывает `lo/hi/n` только при подтверждённых `me_host_render_ok()` и отсутствии отказа, затем очищает состояние. В CSV `me81_lower_us`, `me81_upper_us`, `me81_n` — средние и число за окно.
- **Физический Eco cadence (`pacing.c.inc.c`, `loop.inc.c`, `pacing.a.inc.c`)**:
  - Перед `vid_swap()` сохраняются `pending_new = (g_bb_new != 0)` и `pending_sub_vc = vc`.
  - В обоих местах проверки latch при подтверждённом `vid_flip_latched()` и однозначном `vc - pending_sub_vc == 1` считается `dv` между новыми изображениями: `present_vb1/2/3/4plus`; `dv == 0`, поздний latch, отсутствие latch или перезапись неподтверждённого submit дают `latch_unknown` и сбрасывают последовательность.
  - `pres_reset()` вызывается из `perf_mark_discont()` и `perf_session_reset()`; гистограммы сбрасываются после каждой CSV-строки и при переякоривании окна.
- **Размещение**: `pres_*`, `perf_csv_reanchor()` и прежние холодные помощники лежат в `.text.unlikely`, заполняя разрыв перед `frame_loop`; новых файлов и изменений `gpsp/psp/me/` нет.

Тесты (Docker `gcc:13`): `test_clock_gov` PASS (включая `sizeof(perf_row_t) <= 128`), `test_batt_osd` ok, `test_me_alpha_noop` ok, `test_ge_ppu` ok, `test_scale2x` PASS, FF 12/12, lowlat 11 сценариев + 8/8 мутантов, `test_session_reset` PASS, `ci_greps R6` green.

Release-сборка (pinned `pspdev/pspdev@sha256:b228…52c0`):
- `layout.lock [release] OK` (77 записей, 0 отличий; пины не сдвинуты; slack: `frame_loop=740`, `fe_head=208`, `fe_common=164`, `fe_tail=0`, `core=0`, `ro=46`; перезаписаны только не-пиновые `size frame_loop` `23192 -> 23212` и `at pace_frame` `0x0840 -> 0x0850`).
- `abi_asserts weaknm [release]: ok`; 0 предупреждений C/C++.
- PSP-1000 heap 10 704 284 B; `gbadhoc_me.prx` побайтно идентичен (`26433c36…b0f946`).
- `EBOOT.PBP` SHA256 `d035955c86b80a11fcda5c4884c8d8a1655c523cd247b4ebab4d78629e9880e9`; ELF md5 `ea4ff8cb37225b4c655095fbe022918d`.

### Шаг 6.5a — Eco cadence gate: презентация ровно через 2 VBlank

На PSP Street в Eco (`schema=4`) наблюдался `1-3-1-3`: `vb1=28.3%, vb2=46.4%, vb3=21.4%` (Metroid Fusion), `16.9/65.3/15.8%` (Mario Kart). Быстрый кадр ME успевал retire-нуться на SKIP-итерации и презентовался через 1 VBlank, медленный откладывался на 2; после позднего кадра ранний давал `dv=1`, затем снова `dv=3`.

- **`eco_policy.h`**: в `eco_state_t` добавлены `last_present_vc`/`have_present_vc` (сброс в `eco_reset()`), чистые `eco_defer_present(e, vc)` (держит новый кадр, если с последней презентации прошло < 2 VBlank) и `eco_note_present(e, vc)`.
- **`merend.d.inc.c`**: в `me_rend_present()` после `eco_skip_reblit()` новый кадр (`g_mer_ready != g_mer_last_presented`) при `eco_defer_present(&g_eco, sceDisplayGetVcount())` откладывается на 1 VBlank. Два ME-stage гарантируют, что отложенный stage не перезапишется: следующий post идёт в другой stage, а презентация происходит в начале следующего DRAW-кадра.
- **`pacing.c.inc.c`**: в `lat_swap()` после успешного `vid_swap()` при `g_bb_new` вызывается `eco_note_present(&g_eco, vc)` — фиксируется точный VBlank, на котором защёлкнется новое изображение.
- **Сброс**: `have_present_vc` очищается в `perf_mark_discont()`, `perf_session_reset()` и через `eco_reset()` на старте цикла/смене режима/загрузке состояния/возврате.
- **`test_clock_gov.c`**: модель чередующихся быстрых/медленных завершений ME доказывает, что после gate интервалы ровно `2,2,2,2…`, ни одного `dv == 1`; `fresh_required` и неактивный Eco обходят gate.
- **`PERF_TAG`**: `stage6.5a-...`.

Тесты (Docker `gcc:13`): `test_clock_gov` PASS, `test_batt_osd` ok, `test_me_alpha_noop` ok, `test_ge_ppu` ok, `test_scale2x` PASS, FF 12/12, lowlat 11+8/8, `test_session_reset` PASS, `ci_greps R6` green.

Release-сборка (pinned): `layout.lock [release] OK` (77 записей, 0 отличий; пины не сдвинуты; `fe_common=156`, `ro=46`; перезаписаны только не-пиновые `size frame_loop` и `at pace_frame`), `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++, heap 10 704 284 B, `gbadhoc_me.prx` идентичен (`26433c36…b0f946`).
`EBOOT.PBP` SHA256 `6e56cc81b3c9cc2b620a2942d9af75a1bd22027518dd5515965aae4dc7adc890`; ELF md5 `029d4545e9456b997654a75f80812f5a`.

### Шаг 6.5b — Один проход по tilemap и O(n) раскладка 4bpp по банкам

На PSP Street (fixed 222 MHz, sharp, Auto) `ge_emit_exclusive_us = 3.29 ms` (Metroid Fusion) и `3.38 ms` (Pokémon Emerald) при `ge_atlas_us = 1.16 / 0.89 ms` и `ge_room_sync_us = 0`. Две причины: `ge_ppu_atlas_build()` обходил tilemap, а `ge_ppu_bg_layer()` обходил его заново для каждого window rect; затем для 4bpp каждый активный банк заново сканировал все `n` тайлов дважды.

- **Intra-frame staging (`video_psp.c`)**:
  - `ge_ppu_atlas_build()` для каждого `(band, bg)` делает ОДИН `ge_ppu_bg_band()`, резолвит `slot[tile]` сразу и складывает готовые тайлы в `g_ge_stage[4096]` (обычный `.bss`); запись `g_ge_stage_rec[band][bg]` хранит `start/count/staged`.
  - `ge_ppu_bg_layer()` для любого window rect берёт уже готовый список и только ставит scissor; при переполнении staging (или нулевом списке) слой прозрачно откатывается на прежний обход `ge_ppu_bg_band()` + слоты. Кадр, который раньше проходил, не отказывается.
  - Состояние строго внутри кадра: записи пересоздаются в начале каждого `ge_ppu_atlas_build()`, никакой инвалидации между кадрами нет.
- **O(n) банки**:
  - `ge_ppu_bucket()` — устойчивая counting sort по `bank` на месте: `bank_cnt[16]`, `bank_off[16]`, каждый банк непрерывен.
  - `ge_ppu_tile_batch()` теперь рисует непрерывный срез (`GE_PPU_TILE_CHUNK = 400`) без `tiles[j].bank == bank` в внутреннем цикле; порядок тайлов внутри банка прежний, координаты/UV не менялись.
- **Размещение**: `ge_ppu_bucket`, `ge_ppu_tile_batch`, `ge_ppu_bm_quad` перенесены в `.text.unlikely` (разрыв перед `frame_loop`), `perf_csv_reanchor` — в `fe_head`; пины удержаны. Перезаписан только не-пиновый `pace_frame`.
- **`PERF_TAG`**: `stage6.5b-...`.

Тесты (Docker `gcc:13`): `test_clock_gov` PASS, `test_batt_osd` ok, `test_me_alpha_noop` ok, `test_ge_ppu` ok (включая multi-band/window/4bpp/8bpp/blend фикстуры), `test_scale2x` PASS, FF 12/12, lowlat 11+8/8, `test_session_reset` PASS, `ci_greps R6` green.

Release-сборка (pinned): `layout.lock [release] OK` (77 записей, 0 отличий; пины не сдвинуты; slack: `frame_loop=72`, `fe_head=180`, `fe_common=36`, `fe_tail=0`, `core=0`, `ro=42`), `abi_asserts weaknm [release]: ok`, 0 предупреждений C/C++, heap PSP-1000 10 663 324 B (floor 4 194 304), `gbadhoc_me.prx` идентичен (`26433c36…b0f946`).
`EBOOT.PBP` SHA256 `4b8998a02ffc30ead64d24ba2354fadcd36d4483e383dd592d979a349e6dd725`; ELF md5 `830b0b28b13e1cef1f6ba6068c0023f2`.







