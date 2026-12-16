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
