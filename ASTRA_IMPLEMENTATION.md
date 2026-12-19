# ASTRA — инженерная спецификация для Шагов 1–4

Повторно проверил исходники `eb9e3a0`, включая ME dispatcher, mailbox, оба пути retirement, low-latency pipeline, тестовые extraction-механизмы и программный PPU. Также сверил доступную документацию по аппаратным прерываниям PSP.

**Режим READ-ONLY соблюдён.** Файлы, включая `ASTRA_AUDIT.md`, не изменялись. Сборки и тесты не запускались.

Мои основные решения для реализации следующие.

| Подсистема | Рекомендация | Приоритет |
|---|---|---|
| ME idle | Сохранить cached polling, адаптировать период на низких частотах | Средний |
| Main idle | Использовать существующий блокирующий VBlank wait, убрать бессмысленные ожидания Eco | Высокий |
| ME coherency | Mailbox v4, invalidate-before-read, явное подтверждение успешного результата | Критический |
| Eco pacing | Отдельная политика 1-of-2 с фиксированной фазой и контролем ownership | Критический |
| Governor | Измерение реальных сроков Main и ME, быстрые безопасные пробы понижения | Критический |
| Телеметрия | Независимые накопительные счётчики, RAM ring, обновление OSD каждые 500 мс | Критический |
| Первая оптимизация ME | Исключение заведомо невозможного alpha blending до запуска `stacked` | Высокий |

---

# 1. Энергосбережение ME и Main

## 1.1. Что реально известно про аппаратный сон ME

На PSP существует инструкция Allegrex `halt`, ожидающая прерывания. В литературе по архитектуре PSP описано её применение в системном idle-thread. Существуют и современные реализации обработки software interrupts на Media Engine, включая `meCoreEmitSoftwareInterrupt` и `meLibOnExternalInterrupt`.

Источники — [Allegrex CPU documentation](https://www.psdevwiki.com/psp/CPU), [PSP Hardware Documentation, раздел 4.8](https://hitmen.c02.at/files/yapspd/psp_doc/chap4.html), [psp-media-engine-custom-core](https://github.com/mcidclan/psp-media-engine-custom-core).

Однако я не нашёл опубликованного подтверждения, что такая схема обеспечивает одновременно:

- стабильную работу именно на PSP Street E1000 с 6.60 PROMOD-C2p;
- гарантированное пробуждение менее чем за 200 мкс;
- совместимость с используемым здесь собственным reset vector;
- корректный suspend/resume;
- измеримый выигрыш по потреблению.

Для вашего проекта особенно важен последний пункт про reset vector.

В `gpsp/psp/me/me_stub.S:55–72` выполняется следующее:

```asm
mtc0    zero, CAUSE

...

li      k0, 0x20000000
mtc0    k0, STATUS
sync
```

Устанавливается `CU1`, при этом глобальный бит разрешения прерываний не устанавливается.

Далее управление передаётся непосредственно в `me_dispatch`.

В `gpsp/psp/me/main.c:294–334` проект самостоятельно заменяет reset vector ME, управляет reset и bus clock. Там же задокументирована уже происходившая аппаратная проблема с перезагрузкой консоли после сна.

Чтобы корректно применить аппаратный `halt`, придётся дополнительно реализовать и проверить:

- собственный exception/interrupt vector ME;
- маршрутизацию software interrupt с Main;
- разрешение нужных interrupt masks;
- порядок публикации команды перед сигналом;
- подтверждение и очистку прерывания;
- предотвращение потерянного пробуждения между проверкой mailbox и `halt`;
- восстановление всей конфигурации после suspend.

Это отдельный низкоуровневый исследовательский проект.

**Мой вердикт — исключить аппаратный `halt` из Шагов 1–4.** Даже успешный прототип следует сначала проверять отдельной диагностической программой на конкретной Street.

Одну инструкцию `halt` в существующий dispatcher добавлять категорически нельзя.

---

## 1.2. Текущий idle-loop ME уже оптимизирован лучше, чем кажется

В `gpsp/psp/me/main.c:131–156` обнаружилась важная историческая информация.

Ваш проект уже измерил реальную стоимость polling на железе.

```c
#define ME_IDLE_SPIN 1184u
#define ME_HB_EVERY  32u
```

Одна итерация compiled volatile loop занимает примерно 14 тактов. Измеренные 4096 итераций занимали 173,4 мкс при 333 MHz.

Эта информация подтверждается `gpsp/docs/adr/ADR-0080.md:28`.

Текущий polling использует локальную переменную в кэшируемом стеке ME. Обращение к uncached mailbox происходит периодически. Heartbeat записывается один раз на 32 проверки.

Расчётная задержка между проверками:

\[
T_{poll} \approx \frac{1184 \times 14}{F_{MHz}}\ \text{мкс}
\]

| Частота | Период polling | Среднее ожидание новой команды при случайной фазе |
|---:|---:|---:|
| 333 MHz | 49,8 мкс | 24,9 мкс |
| 300 MHz | 55,3 мкс | 27,6 мкс |
| 266 MHz | 62,3 мкс | 31,2 мкс |
| 222 MHz | 74,7 мкс | 37,3 мкс |
| 166 MHz | 99,9 мкс | 49,9 мкс |
| 133 MHz | 124,6 мкс | 62,3 мкс |
| 100 MHz | 165,8 мкс | 82,9 мкс |
| 75 MHz | **221,0 мкс** | 110,5 мкс |

Это оценка по измеренной стоимости старого compiled loop. Реальный период зависит от кода, задержек памяти и фактической частоты.

На 75 MHz текущий polling уже способен превысить требование 0,2 мс.

### Что я рекомендую

На первом этапе оставить существующий polling для частот 166–333 MHz.

Для низких частот ввести отдельное ограничение числа итераций.

```c
static unsigned me_idle_spin_for_mhz(unsigned mhz)
{
    unsigned n = (mhz * 100u) / 14u;

    if (n > 1184u)
        n = 1184u;

    if (n < 384u)
        n = 384u;

    return n;
}
```

Получается следующая таблица.

| MHz | Итерации | Расчётный период |
|---:|---:|---:|
| 333 | 1184 | 49,8 мкс |
| 222 | 1184 | 74,7 мкс |
| 166 | 1184 | 99,9 мкс |
| 133 | 950 | 100 мкс |
| 100 | 714 | 100 мкс |
| 75 | 535 | 99,9 мкс |

Внутри ME нельзя рассчитывать это при каждой проверке mailbox.

Main вычисляет значение при изменении частоты. ME получает его через согласованное поле команды или mailbox v4 и сохраняет в локальную переменную dispatcher. При понижении частоты новый период необходимо передать до изменения clock, при повышении можно после.

При неопределённой частоте безопасное начальное значение — 512 итераций.

**Важно:** уменьшение числа итераций при низких частотах защищает latency. Само по себе оно увеличивает частоту обращения к шине и не гарантирует энергосбережение.

Увеличение интервала polling также не останавливает исполнение инструкций ME. Основной выигрыш от него приходится на снижение трафика общей памяти.

### Чего делать не стоит

- Вызывать `sceKernelDelayThread` непосредственно из ME dispatcher.
- Использовать инструкции `wait`, `halt` без установленного interrupt path.
- Отключать ME bus clock во время обычного gameplay.
- Перезапускать PRX между кадрами.
- Выполнять uncached polling без задержки.

ME здесь работает как самостоятельный bare-metal процессор. Ему недоступны обычные предположения о работе PSP kernel thread.

---

## 1.3. `ME_CMD_PARK` в действительности сейчас не используется

Это уточнение к предыдущему аудиту.

В `gpsp/psp/me/main.c:265–279` действительно существует обработчик:

```c
case ME_CMD_PARK:
    mb->done_seq = seen;

    for (;;)
    {
        volatile int spin = 65536;

        while (spin--)
            ;

        if (mb->cmd_seq != seen)
            break;

        mb->heartbeat = ++beat;
    }

    continue;
```

Однако среди существующих вызовов `me_post()` в `gpsp/psp/me_host.c` отсутствует отправка `ME_CMD_PARK`.

Более того, комментарий в `gpsp/psp/me/me_mbox.h:53–55` описывает пробуждение через `magic`, тогда как фактическая реализация следит за `cmd_seq`.

Это устаревшая документация контракта.

При оценке в 14 тактов на итерацию текущий PARK даёт примерно:

| Частота | Потенциальная задержка проверки |
|---:|---:|
| 333 MHz | 2,76 мс |
| 222 MHz | 4,13 мс |
| 166 MHz | 5,53 мс |
| 75 MHz | 12,23 мс |

Конкретный цикл PARK необходимо отдельно измерить, поскольку его машинный код может отличаться.

**Никогда не применять существующий PARK между кадрами Eco.**

Для меню его можно исследовать позднее. Условия применения:

1. Завершён предыдущий render.
2. GE больше не читает переиспользуемые stage.
3. Выполнен необходимый `me_host_sync`.
4. Меню действительно остановило эмуляцию.
5. Перед возвращением в игру выполняется `ME_CMD_NOP` с подтверждением завершения.
6. Ожидание пробуждения происходит до начала измеряемого игрового кадра.

Прежде чем реализовывать PARK для меню, я бы измерил потребление обычного polling при 133–166 MHz. В `gpsp/docs/INPROC-RETURN.md:346–353` прямо отмечено, что дополнительный расход батареи от resident ME пока не измерялся.

---

## 1.4. Main CPU уже частично умеет правильно спать

В `gpsp/psp/fe/loop.inc.c:1808–1855` присутствует достаточно разумный механизм:

```c
if (lat_wait_step())
    sceKernelDelayThread(LAT_POLL_US);
else
    sceDisplayWaitVblankStart();
```

В `gpsp/psp/fe/pacing.c.inc.c:165` определено:

```c
#define LAT_POLL_US 150u
```

`lat_wait_step()` решает, требуется ли ещё наблюдать за ME или GE для раннего flip. Если такой необходимости нет, основной поток блокируется до VBlank.

PSPSDK документирует оба механизма — [Thread Manager Library](https://pspdev.github.io/pspsdk/group__ThreadMan.html) и [Display Library](https://pspdev.github.io/pspsdk/pspdisplay_8h.html).

Запрашиваемая задержка `sceKernelDelayThread(150)` не устанавливает аппаратную верхнюю границу времени пробуждения. Планировщик может вернуть управление позже.

### Где реально осталось активное ожидание

| Место | Текущий предел | Что делать |
|---|---:|---|
| `merend.d.inc.c:625–628` | 9000 мкс | Устранить на Eco skip |
| `merend.d.inc.c:772–774` | 50000 мкс | Сохранить защиту входных данных |
| `display.c.inc.c:81–84` | 200000 мкс | Холодный redraw, допустимо блокирующее ожидание после короткого spin |
| `rewind.inc.c:133–135` | 12000 мкс | Отдельно проверить завершение перед доступом к slot |
| `loop.inc.c:1844–1849` | 150 мкс / VBlank | Сохранить существующий механизм |

### Рекомендованный паттерн

Для обычного ожидания завершения render, когда необходимо успеть к определённому deadline:

```c
while (!me_host_idle())
{
    unsigned now = clock_us();
    unsigned elapsed = now - start_us;

    if (elapsed >= timeout_us)
        return TIMEOUT;

    if (can_sleep && remaining_slack_us(now) > 600u)
        sceKernelDelayThread(100u);
    else
        short_poll();
}
```

`600` и `100` мкс — стартовые параметры эксперимента. Их следует проверить на E1000 по распределению реальных пробуждений.

Для ожидания `input_seq` в первой реализации **оставить существующий короткий активный путь**. Этот handshake защищает живые массивы GBA. Если он обычно занимает десятки микросекунд, системное переключение потока способно оказаться дороже.

### Итоговое решение по энергии

| Состояние | Main | ME |
|---|---|---|
| Performance | Текущий absolute VBlank pacing | Cached polling |
| Eco, render | Работа игры, затем штатный pacer | Обычный render или sharp |
| Eco, skip | Без лишнего retire spin и повторного blit | Завершение предыдущей задачи или polling |
| Pause menu | Блокирующее ожидание, отдельная проверка пониженной частоты | Cached polling |
| Длительное меню | Проверить 133–166 MHz | Опциональный PARK после измерений |
| Suspend | Существующий lifecycle | Существующий sysevent/reset lifecycle |

Первая практическая экономия должна прийти от правильного governor, уменьшения количества лишней работы GE и сокращения Main spin.

Проценты экономии батареи без замеров питания я бы в техническое задание не включал.

---

# 2. Минимальный контракт для Шагов 1–3

## 2.1. Общая архитектура изменений

Предлагаю сохранить существующую архитектуру с одним producer, одним ME command в полёте и двумя stage.

```text
                  Main CPU

        fe_host_run_frame()
                 │
                 ▼
         VCOUNT 160 capture
                 │
          ┌──────┴──────┐
          │             │
       GE accepts    GE rejects
          │             │
       GE PPU           │
       1x output        │
          │             │
          └──────┬──────┘
                 ▼
       Publish descriptor
                 │
                 ▼
          ME_CMD_RENDER
                 │
          ME input_seq
                 │
          ┌──────┴─────────┐
          ▼                ▼
    Main continues    ME render/2x
                           │
                        done_seq
                           │
                    validate result
                           │
                         READY
                           │
                      GE present
                           │
                      LCD latch
```

Никакой дополнительной очереди render jobs, третьего capture и изменения политики владения памятью на первом этапе не требуется.

### Распределение по файлам

Все пути ниже относятся к `gpsp/`.

| Файл | Ответственность |
|---|---|
| `psp/me/me_mbox.h` | Mailbox v4 и формальный контракт |
| `psp/me/main.c` | Публикация готовности dispatcher, done, idle |
| `psp/me/me_render_glue.cc` | Инвалидация, snapshot, validation, render |
| `psp/me_host.c` | Публикация команд и проверка завершения |
| `psp/fe/merend.b.inc.c` | Состояние pending и stage |
| `psp/fe/merend.c.inc.c` | Lifecycle, teardown, visible-post policy |
| `psp/fe/merend.d.inc.c` | Post, retire, present |
| `psp/fe/display.a.inc.c` | Состояния clock и Eco |
| `psp/fe/display.c.inc.c` | Совместимость с redraw цветового preview |
| `psp/fe/pacing.a.inc.c` | Накопительные измерения, CSV ring |
| `psp/fe/pacing.c.inc.c` | Submit, latch, deadline |
| `psp/fe/pacing.d.inc.c` | DFR и классификация частоты |
| `psp/fe/loop.inc.c` | Управление фазой и точки вызовов |
| `psp/clock_gov.h` | Чистая математическая модель governor |
| `psp/osd_psp.c` | Компактное отображение |
| `psp/fe/session.inc.c` | Инициализация измерений |
| `psp/fe/teardown.inc.c` | Выгрузка накопленного CSV |

Фрагменты `psp/fe/*.inc.c` здесь обозначают логические места изменений. Согласно `AGENTS.md:110–129`, физически изменения frontend должны проходить через inverse/replay и cutlist.

---

# 2.2. Шаг 1 — правильное измерение производительности

## Принцип №1. Монотонные счётчики без сброса активного состояния

Текущую структуру `perf_win` в `psp/fe/pacing.a.inc.c:239–253` предлагаю разделить на три независимые части.

```c
typedef struct perf_totals
{
    uint32_t emu_done;
    uint32_t draw_done;

    uint32_t submitted;
    uint32_t latched;
    uint32_t dropped;

    uint32_t ge_attempt;
    uint32_t ge_accept;
    uint32_t me_post;

    uint32_t eco_skip;
    uint32_t audio_under;

    uint64_t core_exclusive_us;
    uint64_t gu_host_us;
    uint64_t me_wait_us;

    uint64_t me_observed_us;

} perf_totals_t;
```

```c
typedef struct perf_snapshot
{
    uint32_t now_us;
    perf_totals_t totals;

} perf_snapshot_t;
```

```c
typedef struct perf_inflight
{
    uint32_t seq;
    uint32_t post_us;
    uint32_t input_us;
    uint32_t last_busy_us;

    uint32_t guest_seq;

    uint8_t active;
    uint8_t route;

} perf_inflight_t;
```

Предусмотреть три независимых snapshot:

- `osd_snapshot` — каждые 500 мс;
- `csv_snapshot` — каждые 1000 мс;
- `gov_snapshot` — каждые 250 мс.

Ни один из них не должен обнулять `perf_inflight_t`.

Текущий `perf_window_reset()` в `loop.inc.c:48–54` сбрасывает всю структуру, включая незакрытый ME-интервал и состояние окна governor. Эту связь необходимо устранить.

Счётчики длительностей могут быть 64-битными, поскольку их пишет единственный основной поток. Деление и форматирование выполняются только при закрытии окон.

---

## Принцип №2. FPS рассчитывать по завершённым кадрам

В `frontend-common/fe_host.c:7225` после выполнения обычного GBA-кадра увеличивается `frame_count`.

Есть accessor:

```c
unsigned fe_host_frame_count(void);
```

Для обычного GBA-сценария это подходящий источник подтверждения работы.

Рекомендуемый контракт:

```c
before = fe_host_frame_count();

t0 = clock_us();
fe_host_run_frame();
t1 = clock_us();

after = fe_host_frame_count();

advanced = after - before;
```

При обычном одиночном gameplay принимается `advanced == 1`.

Если произошли reset, state load, смена сессии или иное нарушение непрерывности, открыть новое измерительное окно. Не интерпретировать произвольную дельту как количество выполненных кадров.

В multiplier FF учитывать каждый реально завершённый внутренний вызов.

Формула:

\[
FPS_{emu}=\frac{\Delta emu\_done\cdot10^6}{\Delta t_{\mu s}}
\]

Для отображения одного знака после запятой:

```c
fps10 =
    ((uint64_t)delta_emu * 10000000ull + elapsed_us / 2u)
    / elapsed_us;
```

Для `drw`:

```c
draw10 =
    ((uint64_t)delta_draw * 10000000ull + elapsed_us / 2u)
    / elapsed_us;
```

Сначала сохраняется полностью согласованный baseline — время и значение всех счётчиков. Далее используются только дельты между такими же snapshot.

Это устраняет текущий ложный `+1 FPS`.

### Что именно означает drw

Зафиксировать три разных события.

| Счётчик | Инкремент |
|---|---|
| `draw_done` | Успешно завершено создание новой картинки |
| `submitted` | Успешный submit нового игрового изображения через `vid_swap()` |
| `latched` | Подтверждено переключение LCD на соответствующий framebuffer |

На экране показывать привычное `FPS (drw)`.

Для диагностики стабильности governor использовать также `latched`.

Точки учёта `draw_done`:

- успешный обычный retire ME;
- успешный early retire ME;
- прямой GE render без ME stage;
- CPU renderer, только когда передан новый `pix`.

Исключить повторный present старой картинки, menu redraw, приватные rewind-кадры и отказанный render.

Прямой GE-путь сейчас требует отдельного исправления в `merend.d.inc.c:739–750`.

### Подтверждение LCD

В `psp/video_psp.c:2088–2145` уже реализован корректный трёхбуферный `PSP_DISPLAY_SETBUF_NEXTFRAME`.

В `psp/fe/pacing.c.inc.c:16–73` используется `vid_flip_latched()`.

Добавить минимальную связь:

```c
typedef struct perf_flip
{
    uint32_t image_seq;
    uint32_t submit_vc;
    uint32_t submit_us;
    uint8_t  pending;
    uint8_t  new_image;

} perf_flip_t;
```

При успешном игровом submit сохранить identity соответствующего изображения.

При последующем `vid_flip_latched()` увеличить `latched` ровно один раз.

Если новый submit заменил предыдущий до подтверждения, зарегистрировать неподтверждённый результат. Не объявлять его автоматически пропущенным, если точное положение VBlank неизвестно.

Измерение должно учитывать, что в tier 1 встречаются два submit за одну итерацию frontend.

---

# 2.3. Как правильно посчитать C%, M%, G%

Здесь необходимо дать честные инженерные определения.

PSP не предоставляет вашему текущему коду подтверждённых независимых аппаратных счётчиков загрузки всех трёх процессоров.

Поэтому предлагаю следующую семантику.

| Обозначение | Что измеряется |
|---|---|
| `C%` | Доля времени, занятого основным эмуляционным кодом без вложенных GU и ME wait |
| `M%` | Наблюдаемая доля времени существования активной задачи ME |
| `G%` | Доля времени Main, потраченная на GU/GE-путь, включая ожидание завершения |

`G%` будет отражать стоимость graphics pipeline для Main. Настоящую аппаратную occupancy GE из этих таймеров получить нельзя.

Для `M%` важно учитывать погрешность позднего обнаружения завершения задачи.

## Устранение двойного учёта GU

В текущем проекте `perf_gu_add()` вызывается как внутри `fe_host_run_frame()`, так и вне него.

Самый дешёвый способ исправить это — сохранить значение накопительных счётчиков перед выполнением core.

```c
uint64_t gu0 = total.gu_host_us;
uint64_t wait0 = total.me_wait_us;

uint32_t t0 = clock_us();

fe_host_run_frame();

uint32_t raw = clock_us() - t0;

uint32_t nested_gu =
    (uint32_t)(total.gu_host_us - gu0);

uint32_t nested_wait =
    (uint32_t)(total.me_wait_us - wait0);

uint32_t exclusive =
    sat_sub(raw, nested_gu + nested_wait);

total.core_exclusive_us += exclusive;
```

При условии, что GU-таймеры и ME wait не перекрываются между собой.

Если появляются вложенные GU-таймеры, использовать счётчик глубины `gu_depth` и учитывать интервал лишь при переходах `0→1` и `1→0`.

Для поиска ошибок добавить диагностический счётчик случаев:

```c
nested_gu + nested_wait > raw
```

Не скрывать систематическую ошибку одним `sat_sub()`.

### Какие операции GU сейчас необходимо дополнительно охватить

- `merend.d.inc.c:716–735` — учитывать время проверки и отказа GE тоже.
- `merend.d.inc.c:291–295` — `vid_gu_flush()`.
- `merend.d.inc.c:575–589` — deferred present.
- `loop.inc.c:1274–1276` — loop-top present.
- `pacing.c.inc.c:269–280` — `ll_present()`.
- `pacing.d.inc.c:52–66` — `dfr_present()`.
- `pacing.c.inc.c:36–39` — `vid_swap()`.
- `merend.d.inc.c:967–980` — CPU renderer presentation.

В текущей версии часть дополнительных путей выпадает из измерения.

## Формулы overlay

Для окна длительностью `E` микросекунд:

\[
C=100\frac{\Delta core\_exclusive\_us}{E}
\]

\[
G=100\frac{\Delta gu\_host\_us}{E}
\]

\[
M_{\text{observed}}=
100\frac{\Delta me\_observed\_us}{E}
\]

Отдельно в CSV:

\[
W=100\frac{\Delta me\_wait\_us}{E}
\]

`C + G + W` отражают измеренную часть времени Main. Остаток приходится на frontend, другие операции, preemption и ожидание VBlank.

`M` может перекрываться с `C` и `G`. Сумма трёх отображаемых процентов закономерно может превышать 100%.

---

## Измерение ME без фиктивной точности

Текущий `perf_me_posted()` вызывается в `merend.d.inc.c:803–804`, уже после ожидания `input_seq`.

Перенести начало измеряемого интервала к фактической публикации `cmd_seq`.

Нужны четыре временные точки:

```text
P = публикация render command
I = подтверждение input_seq
B = последнее наблюдение busy
D = первое наблюдение done
```

Тогда:

```text
input_handshake_us = I - P
me_lower_us        = B - P
me_upper_us        = D - P
measurement_gap_us = D - B
```

Если `B` отсутствует, принять `B=P`.

Фактическое завершение работы ME находится между `B` и `D`. Эти границы относятся к времени обслуживания команды, включая задержку запуска.

Для OSD можно показывать оценку:

\[
M_{est}=\frac{M_{lower}+M_{upper}}{2}
\]

Это приближение, особенно при длительном выполнении Main без наблюдения mailbox.

Для governor использовать границы вместе с реальными deadline misses. Нельзя автоматически повышать частоту по одному `me_upper_us`, если `measurement_gap_us` большой.

Задачу, пересекающую границу окна, необходимо распределять по пересечению временного интервала задачи с окном. Для незавершённой задачи сохранять состояние до следующего наблюдения.

Не вводить отдельный постоянно активный polling thread ради красивого процента ME.

В `DEVLOG_MOD.md:494–500` уже документировано, что COP0 `$9` и `0xBC600000` не давали работающего локального таймера ME на Street.

---

# 2.4. RAM ring для perf_log.csv

## Размещение

Рекомендую отдельное хранилище фиксированного размера, не связанное с volatile pool графического движка.

Например, в новом файле:

```text
gpsp/psp/perf_store.c
gpsp/psp/perf_store.h
```

Это позволит убрать форматирование CSV и Memory Stick I/O из горячего frontend TU.

Новый объект нужно явно разместить в подходящей группе linker layout.

### Структура

```c
#define PERF_RING_ROWS 512u

typedef struct perf_row
{
    uint32_t t_s;
    uint32_t elapsed_us;

    uint32_t emu;
    uint32_t drawn;
    uint32_t latched;

    uint32_t core_us;
    uint32_t me_wait_us;
    uint32_t me_lower_us;
    uint32_t me_upper_us;
    uint32_t gu_us;

    uint32_t smc;
    uint32_t dma;

    uint32_t ge_attempt;
    uint32_t ge_accept;
    uint32_t ge_why;

    uint32_t audio_min;
    uint32_t audio_under;

    uint16_t cpu_mhz;
    uint16_t bus_mhz;
    uint16_t target_mhz;

    uint8_t clock_mode;
    uint8_t smooth;

} perf_row_t;
```

Добавить необходимые существующие GE diagnostic fields и контролировать размер:

```c
_Static_assert(sizeof(perf_row_t) <= 128,
               "perf row exceeded budget");
```

512 × 128 B = **64 KiB максимум**.

Это 8 минут 32 секунды истории при одной записи в секунду.

При необходимости полного длительного логирования можно увеличить до 1024 строк после проверки layout и PSP-1000 heap.

### Горячий путь

Раз в секунду:

```c
perf_ring_push(&row);
```

Одна запись структуры в RAM.

Запрещённые операции в этом пути:

```text
fopen
fseek
ftell
fprintf
fflush
fclose
sceIoSync
```

При переполнении сохранять последние 512 строк, увеличивая `lost_rows`. В CSV при выгрузке записывать количество потерянных строк.

Не блокировать игру в момент переполнения.

### Когда выгружать

1. После фактического перехода в pause menu.
2. При возврате в список игр.
3. При штатном завершении игровой сессии.
4. При ручном запросе диагностики, если позднее добавите такую команду.

Не выполнять файловый I/O непосредственно из power callback.

Во время suspend приоритет принадлежит существующему механизму сохранения SRAM и quiesce. Потеря диагностических строк предпочтительнее задержки или нарушения suspend.

### Совместимость с CSV

Сохранить порядок первых 24 колонок существующего `PERF_CSV_HEADER` в `pacing.a.inc.c:256–260`.

Для расширенного формата добавить версию схемы. Если найден старый файл, не дописывать в него несовместимые строки под прежним заголовком. Использовать отдельный `perf_log_v2.csv` либо контролируемую ротацию старого журнала.

Сохранить `# session`, добавить туда:

```text
schema
build
me_abi
clock_mode
requested_mhz
actual_mhz
bus_mhz
smooth
game
```

**Компромисс RAM ring** — при аварийном выключении последние невыгруженные данные теряются. Для специальных crash-диагностик можно сохранить отдельный режим непосредственной записи с явным включением.

---

# 2.5. Компактный угловой overlay

Текущий код уже содержит необходимую инфраструктуру.

- `psp/fe/loop.inc.c:1294–1375`
- `psp/osd_psp.c:43,92–97,316–323`

Буфер `chip_fps_txt[64]` достаточен.

Рекомендуемый внешний вид:

```text
59.7 (59.7) 222MHz C61% M74% G12%
```

Для Eco:

```text
59.7 (29.9) 166MHz C68% M39% G7%
```

Форматирование целочисленное:

```c
snprintf(buf, sizeof(buf),
         "%u.%u (%u.%u) %uMHz C%u%% M%u%% G%u%%",
         emu10 / 10, emu10 % 10,
         draw10 / 10, draw10 % 10,
         mhz, cpu_pct, me_pct, gu_pct);
```

Обновление строки каждые 500 мс:

```c
if ((uint32_t)(now - last_update) >= 500000u)
    perf_osd_update(now);
```

Сам текст продолжает отображаться на каждом реально рисуемом кадре.

### Как избежать скачков 58/60/62 FPS

Окно в 500 мс имеет дискретность около двух FPS.

Поэтому рекомендую:

- частота обновления текста — 2 Hz;
- FPS рассчитывать по скользящему окну из четырёх последних полусекундных интервалов;
- CPU/ME/GU рассчитывать по последним двум интервалам;
- MHz показывать текущие, без усреднения.

Суммировать нужно исходные дельты времени и событий, затем делить.

Усреднение уже округлённых значений FPS даст дополнительную ошибку.

### Важная скрытая проблема

В `psp/osd_psp.c:202–245` функция `osd_side_batt()` пытается забрать FPS в компактную боковую панель батареи через `batt_fps_compact()`.

Далее основной текст рисуется только при:

```c
if (chip_fps_txt[0] && !took_fps)
```

Расширенный overlay может потерять часть полей из-за этой логики.

Для диагностической длинной строки отключить её поглощение боковой панелью. Существующий короткий FPS оставить совместимым с компактным отображением.

Также проверять реальную ширину через `vid_text_w()`. При пересечении с FF chip использовать две строки:

```text
59.7 (29.9) 166MHz
C68% M39% G7%
```

Обновление telemetry не должно самостоятельно инициировать дополнительный игровой blit в Eco.

---

# 3. Шаг 2 — точный контракт mailbox и устранение гонки `0x81 → 0x01`

## 3.1. Подтверждённая проблема

В `gpsp/psp/me/me_render_glue.cc:150–165` сейчас фактически выполняется:

```c
me_render_desc *d =
    (me_render_desc *)(mb->arg0 & ~0x40000000u);

int want_2x_only =
    d->scale2x_magic == ME_SCALE2X_MAGIC &&
    d->scale2x_en == ME_SCALE2X_SHARP &&
    ...;

me_inv((unsigned int)d, sizeof(*d));
```

Расчёт `want_2x_only` происходит до актуализации descriptor.

Далее:

```c
if (!d->vram || !d->capture ||
    (!d->out && !want_2x_only) ||
    (!d->out_pitch && !want_2x_only))
{
    mb->input_seq = seq;
    return 0;
}
```

`refused_seq` не устанавливается.

Сценарий:

| Поле | Предыдущий GE-кадр | Следующий ME-кадр |
|---|---:|---:|
| `scale2x_en` | `0x81` | `0x01` |
| `out` | Адрес GE stage | `0` |
| `scale2x_out` | Валидный | Валидный |
| `want_2x_only` | false | true |

Старое значение из ME D-cache может оставить `want_2x_only=false` для нового дескриптора.

Именно поэтому необходима целостная публикация команды и результата.

---

## 3.2. Выбор ABI

**Рекомендую `ME_MBOX_VERSION = 4`.**

В `gpsp/psp/me/me_mbox.h:37` сейчас используется версия 3.

Проверка `magic + version` уже присутствует в `gpsp/psp/me_host.c:298–327`.

Нет смысла усложнять эту конкретную поставку поддержкой всех предыдущих вариаций sharp.

Сохранить существующие offsets полей. В конец `me_mbox` можно добавить:

```c
volatile unsigned int render_ok_seq;
volatile unsigned int render_error;
```

После согласования версии v4 эти поля позволяют положительно подтвердить выполнение новой команды.

Либо можно обойтись существующим `refused_seq`, если каждый возможный выход проходит единый обработчик завершения, а reset не выдаёт ложный success. Я предпочитаю явный `render_ok_seq` как дополнительную защиту.

Для новых полей необходима защита от обращения к увеличенному mailbox до завершения согласования с host. Особенно это важно при запуске нового PRX со старым EBOOT.

Проверки размеров:

```c
static_assert(sizeof(me_render_desc) <= 128,
              "ME descriptor too large");

static_assert(sizeof(me_mbox) <= 128,
              "ME mailbox too large");
```

Текущий `me_render_desc` содержит 17 32-битных полей, то есть 68 B.

Он занимает части двух 64-байтных cache lines.

Инвалидировать только первые 64 B нельзя.

Для heap fallback в `merend.d.inc.c:194–195` желательно также резервировать полные 128 B с выравниванием 64, как уже делается в volatile carve.

---

## 3.3. Host — точный порядок публикации

Файлы:

```text
psp/fe/merend.d.inc.c
psp/me_host.c
```

### Шаг A. Выбрать свободный stage

Проверить:

```text
ME up
нет незавершённой предыдущей команды
out != ready
out не принадлежит GE reader
capture не принадлежит предыдущему ME job
```

Существующий `vid_gu_flush()` в `me_rend_fill_desc()` пока сохранить.

Он предотвращает повторную запись в stage, который ещё читает GE.

### Шаг B. Подготовить входы

Для software render:

```text
writeback dirty VRAM pages или full VRAM
writeback OAM
writeback palette
writeback dirty map
writeback capture
writeback использованного log
```

Для GE → ME sharp:

```text
завершить GE copy
подтвердить готовность 1x stage
не переписывать результат GE старой cached-копией Main
```

### Шаг C. Сформировать окончательный descriptor

Все поля должны быть заполнены до публикации.

Сейчас `me_rend_fill_desc()` сначала публикует descriptor на строке 431, затем `merend.d.inc.c:755–762` меняет его ещё раз для `FROM_OUT`.

Объединить это в одну окончательную запись.

Допустимые варианты:

| Путь | `scale2x_en` | `out` | `scale2x_out` |
|---|---:|---|---|
| ME 1x | `0x00` | Валиден | 0 |
| ME sharp only | `0x01` | 0 | Валиден |
| ME sharp + rewind 1x | `0x01` | Валиден | Валиден |
| GE → ME sharp | `0x81` | Валиден | Валиден |
| Color preview | `0x00` | Валиден | 0 |

Особенно важно сохранить последнюю строку.

`psp/fe/display.c.inc.c:56–78` намеренно выставляет `scale2x_magic=0` и запускает обычный 1x redraw. Безусловная проверка `ME_SCALE2X_MAGIC` для всех команд сломает preview.

### Шаг D. Опубликовать descriptor

```c
sceKernelDcacheWritebackRange(
    g_mer_desc,
    sizeof(*g_mer_desc));

__asm__ volatile("sync" ::: "memory");
```

Затем через uncached mailbox:

```c
mb->cmd  = ME_CMD_RENDER;
mb->arg0 = desc_uncached;

/* Остальные параметры команды. */

__asm__ volatile("sync" ::: "memory");

mb->cmd_seq = next_seq;
```

`cmd_seq` записывается последним.

Не изменять descriptor до завершения команды. Хотя ME будет использовать локальный snapshot, такое ограничение сохраняет простую модель владения и облегчает диагностику.

---

## 3.4. ME — точный порядок чтения

Файл `psp/me/me_render_glue.cc`.

Приведённый далее код показывает контракт. Это псевдокод для реализации с учётом freestanding ME PRX.

```cpp
extern "C" unsigned int me_render_run(
    volatile me_mbox *mb,
    unsigned int seq)
{
    const unsigned addr =
        mb->arg0 & ~0x40000000u;

    if (!addr || (addr & 63u))
        return me_render_refuse(mb, seq, ME_ERR_DESC);

    const volatile me_render_desc *shared =
        (const volatile me_render_desc *)addr;

    me_inv(addr, sizeof(me_render_desc));

    __asm__ volatile("sync" ::: "memory");

    me_render_local d;

    me_snapshot_desc(&d, shared);

    __asm__ volatile("" ::: "memory");

    /* Далее работаем только с d. */

    ...
}
```

### Каким должен быть `me_render_local`

Локальная структура с такими же полями типа `unsigned int`, без `volatile`.

Копировать явно:

```cpp
d.vram          = shared->vram;
d.oam           = shared->oam;
d.palette       = shared->palette;
d.capture       = shared->capture;
d.out           = shared->out;
d.out_pitch     = shared->out_pitch;
d.vram_clean    = shared->vram_clean;

d.work          = shared->work;
d.work_bytes    = shared->work_bytes;
d.work_gen      = shared->work_gen;

d.color_magic   = shared->color_magic;
d.color_mode    = shared->color_mode;
d.color_lut     = shared->color_lut;

d.scale2x_magic = shared->scale2x_magic;
d.scale2x_en    = shared->scale2x_en;
d.scale2x_out   = shared->scale2x_out;
d.scale2x_pitch = shared->scale2x_pitch;
```

Это позволяет GCC держать часто используемые значения в регистрах и устраняет повторные обращения к `volatile` descriptor.

Не использовать непроверенный `memcpy`, снимающий квалификаторы `volatile`, и не добавлять зависимость от неожиданного runtime helper.

После компиляции обязательно проверить дизассемблированный `me_render_run()`.

**До завершения `me_inv` не должно быть ни одной загрузки поля descriptor.**

---

## 3.5. ME — validation

Сначала классифицировать descriptor.

```cpp
bool has_s2x =
    d.scale2x_magic == ME_SCALE2X_MAGIC;

bool sharp =
    has_s2x &&
    d.scale2x_en == ME_SCALE2X_SHARP;

bool from_out =
    has_s2x &&
    d.scale2x_en ==
        (ME_SCALE2X_SHARP | ME_SCALE2X_FROM_OUT);

bool only_2x =
    sharp && !d.out;
```

Затем проверить комбинации.

### Для GE → ME

Необходимы:

- корректный 1x источник;
- корректный 2x destination;
- допустимые pitch;
- выравнивание;
- отсутствие недопустимого перекрытия буферов;
- подтверждённый kernel `ME_SCALE2X_SHARP`.

В этом пути не нужно требовать валидные `vram`, `capture` и `work`, если они фактически не используются.

### Для software render

Необходимы:

- `vram`;
- `oam`;
- `palette`;
- `capture`;
- действительная work area;
- `work_bytes >= ME_WORK_BYTES`;
- `out` либо валидный режим `only_2x`;
- корректные параметры каждого запрошенного результата.

Для текущего production ABI лучше проверять конкретные допустимые значения pitch, а не разрешать произвольные чрезмерно большие strides.

Неизвестный kernel, неизвестные flags или установленный `scale2x_en` с неверным magic должны приводить к отказу.

В нынешнем `me_render_glue.cc:192–197` неизвестный kernel способен завершиться только вычислением checksum. Аналогично на строках 407–424 выход может остаться незаписанным. Это необходимо закрыть.

---

## 3.6. Все отказы через одну функцию

```cpp
static unsigned me_render_refuse(
    volatile me_mbox *mb,
    unsigned seq,
    unsigned error)
{
    mb->render_error = error;
    mb->refused_seq  = seq;

    __asm__ volatile("sync" ::: "memory");

    mb->input_seq = seq;

    return 0;
}
```

Рекомендуемые коды:

```c
enum
{
    ME_ERR_NONE = 0,
    ME_ERR_DESC,
    ME_ERR_FLAGS,
    ME_ERR_INPUT,
    ME_ERR_OUTPUT,
    ME_ERR_SCALE2X,
    ME_ERR_WORK
};
```

Отказ обязан освободить host от ожидания `input_seq`.

`done_seq` записывает существующий dispatcher в `psp/me/main.c:285–288`.

Не передавать ответственность за `done_seq` отдельным веткам рендера.

### Успешное завершение

Для software-пути:

```text
invalidate входы
скопировать live VRAM/OAM/palette
завершить чтение live map
sync
input_seq = seq
invalidate capture/log
render
записать 1x при необходимости
записать sharp 2x при необходимости
writeback выходов
sync
render_error = 0
render_ok_seq = seq
return checksum
```

Для `FROM_OUT`:

```text
проверить descriptor
input_seq = seq
invalidate GE-generated source
выполнить sharp
writeback
sync
render_error = 0
render_ok_seq = seq
return checksum
```

Затем общий dispatcher:

```c
mb->result = result;

__asm__ volatile("sync" ::: "memory");

mb->done_seq = seen;
```

Для каждой новой команды предусмотреть однозначное начальное состояние result flags. Serial sequence zero зарезервировать, корректно обработать wrap и сброс после повторного запуска ME.

---

## 3.7. Host — публикация валидного stage

Сейчас `merend.d.inc.c:407–426` выставляет:

```c
g_mer_stage_2x_valid[out] = mode;
```

до фактического завершения рендера.

Это следует изменить.

Добавить маленькую структуру ожидаемого результата:

```c
typedef struct mer_pending_info
{
    unsigned command_seq;
    unsigned image_seq;
    unsigned work_gen;

    unsigned char stage;
    unsigned char expect_1x;
    unsigned char expect_2x;
    unsigned char route;

} mer_pending_info_t;
```

Поскольку команда только одна, достаточно одного объекта.

При post:

```c
g_mer_stage_1x_valid[out] = 0;
g_mer_stage_2x_valid[out] = 0;
```

Параметры будущего результата сохраняются в `pending_info`.

Обе точки retirement должны вызывать одну общую процедуру подтверждения.

Условия:

```text
done_seq == pending.command_seq
render_ok_seq == pending.command_seq
refused_seq != pending.command_seq
work_gen соответствует текущему состоянию
stage соответствует pending
```

После проверки:

```c
g_mer_stage_1x_valid[out] = pending.expect_1x;
g_mer_stage_2x_valid[out] = pending.expect_2x;
```

Только затем допускается:

```c
g_mer_ready = out;
```

Сохранить отдельное поведение `g_mer_priv[]` для rewind.

При ошибке оставлять stage невалидным, не увеличивать `draw_done`, выполнять существующий teardown и переход на безопасный CPU fallback.

### Обе точки retirement обязательны

- `merend.d.inc.c:530–559` — `me_rend_retire_if_idle()`.
- `merend.d.inc.c:637–660` — `me_rend_frame()`.

Сейчас одна и та же процедура фактически продублирована.

Было бы правильно выделить общий helper уровня `mer_commit_completed()`.

Для тестов необходимо включить именно production helper в извлекаемый код обеих моделей либо вынести его в общий небольшой header. Не создавать отдельную копию алгоритма в тестах.

---

## 3.8. Проверки Шага 2

В проекте уже существует отличная основа:

```text
gpsp/tools/e2e/me_module_twin/mtm_driver.c
```

На строках 129–147 реальный descriptor передаётся в `mep_me_render_run()`. На строках 181–212 уже есть сценарии rebuild, sleep, move, refuse.

Расширить их следующими случаями.

| Тест | Ожидаемый результат |
|---|---|
| `0x81 → 0x01` | Новый результат 2x корректен при `out=0` |
| `0x01 → 0x81` | Используется GE-generated source |
| `0x01 → 0x00` | Корректный 1x |
| `0x00 → 0x01` | Корректный 2x |
| Неизвестный kernel | Explicit refusal |
| Невыровненный `scale2x_out` | Explicit refusal |
| Нулевой live input | Explicit refusal |
| Неверный work size | Explicit refusal |
| Rewind 1x+2x | Оба выхода валидны |
| Color preview | Работает при `scale2x_magic=0` |
| Старый PRX | Отказ ABI handshake |
| Resume + прежний адрес work | Полная повторная инициализация |
| Неверный `render_ok_seq` | Stage не принимается |

Desktop twin сам по себе не моделирует реальный некогерентный D-cache PSP. Для проверки порядка invalidate нужен отдельный тест со stale descriptor model и последующий hardware stress test.

---

# 4. Шаг 3 — правильный Eco без повреждения FF

## 4.1. Состояние Eco

Предлагаю оставить FF полностью самостоятельным механизмом.

```c
typedef struct eco_state
{
    unsigned image_seq;
    unsigned pair_seq;

    unsigned char active;
    unsigned char phase;
    unsigned char skip_this;
    unsigned char fresh_required;

} eco_state_t;
```

```text
phase = 0 → DRAW
phase = 1 → SKIP
```

Режим активируется при выполнении условий:

```c
eco_active =
    psp_clock_mode() == PCFG_CLOCK_ECO &&
    !ff_engaged &&
    !g_ff_gate &&
    !g_ff_mult &&
    !g_ff_uncapped &&
    !session &&
    !link_session_any() &&
    !mer_rewind_busy();
```

Первую реализацию ограничить одиночным GBA без активного rewind replay. Существующие правила записи rewind и ownership необходимо сохранить.

В штатном GB/GBC-пути сохранить существующую семантику настройки до отдельной проверки.

---

## 4.2. Переключать фазу только после реального кадра

Сейчас в `loop.inc.c:1196–1207`:

```c
skip_ovr = g_eco_skip;
g_eco_skip ^= 1;
```

Заменить логически на:

```c
if (eco_active)
{
    eco.skip_this = eco.phase;
    skip_ovr = eco.skip_this;
}
```

После подтверждённого завершения гостевого кадра:

```c
if (eco.active && advanced == 1)
{
    if (eco.phase)
        eco.pair_seq++;

    eco.phase ^= 1u;
}
```

При следующем вызове `fe_host_skip_override()` передаётся новая фаза.

Не менять фазу в следующих ситуациях:

- `wake_service()` вернул `continue`;
- `fe_host_rfu_gate()` не пропустил кадр;
- произошёл pause;
- выполняется rewind;
- текущий tick не завершил guest frame.

Сбрасывать в DRAW при:

- загрузке ROM;
- входе в Eco;
- выходе из FF;
- возврате из меню;
- state load;
- resume;
- смене renderer ownership.

---

## 4.3. Устранение ожидания на skip

Критическая точка — `psp/fe/merend.d.inc.c:612–692`.

Сейчас:

```c
unsigned budget = g_ff_gate
    ? (emulated ? MER_INPUT_US : 0u)
    : MER_RETIRE_US;
```

Минимальное изменение политики:

```c
const int eco_skip =
    eco.active &&
    eco.skip_this &&
    !emulated;
```

При `eco_skip`:

```c
if (g_mer_pending >= 0 && !me_host_idle())
    goto present;
```

Если ME уже закончил, выполнить обычный retirement с проверкой результата.

Требуемая семантика:

| Состояние | DRAW | SKIP |
|---|---|---|
| Нет pending | Новый post | Ничего |
| Pending завершён | Retire и новый post | Только retire |
| Pending занят | Ограниченное ожидание | Немедленный выход |
| Pending refused | Teardown | Teardown при обнаружении |
| ME завис | Watchdog | Watchdog сохраняется |

**Недостаточно установить `budget=0`.**

В противном случае выполнение попадёт в ветку `merend.d.inc.c:681–692`:

```c
TEL(merend_tel.drops++);

if (++g_mer_miss >= MER_MISS_LIMIT)
    ...
```

Естественное продолжение render через skip станет ложным drop.

При `eco_skip` запрещено:

- увеличивать `g_mer_miss`;
- увеличивать `merend_tel.drops`;
- менять `g_mer_cur`;
- публиковать новую команду;
- освобождать capture предыдущей задачи;
- очищать dirty map как будто новый snapshot был скопирован.

Существующую ветку `present:` и heartbeat watchdog сохранить.

---

## 4.4. Устранение повторного blit

Сейчас `me_rend_present()` в `merend.d.inc.c:483–512` имеет защиту:

```c
if (g_ff_gate &&
    g_mer_ready == g_mer_last_presented)
    return;
```

Для Eco необходим независимый guard.

Минимальная форма:

```c
if (eco.active &&
    !eco.fresh_required &&
    g_mer_ready == g_mer_last_presented)
    return;
```

Условие обязательно должно учитывать появление новой картинки.

**Запрещено просто писать:**

```c
if (eco.skip_this)
    return;
```

Это потеряет готовый результат предыдущего DRAW, который ME мог завершить именно во время SKIP.

Для окончательной реализации предпочтительнее сравнивать `image_seq`, потому что числовой индекс stage повторно используется.

При наличии двух stage:

```c
if (eco.active &&
    ready_image_seq == last_blitted_image_seq &&
    !force_redraw)
    return;
```

`force_redraw` выставлять при смене настроек вывода, wake overlay, необходимости восстановить игровую картинку, изменившемся HUD и иных явных причинах перерисовки.

Для CPU fallback отдельно изменить `plat_video_frame()` в `merend.d.inc.c:942–970`.

Сейчас при `pix==NULL` он может повторно вызывать `vid_draw_frame(cur_frame, ...)`.

При штатном Eco skip:

```c
if (eco.active &&
    eco.skip_this &&
    !pix &&
    !force_redraw)
    return;
```

В `psp/video_psp.c:2097–2103` уже реализовано правильное поведение:

```c
if (!g_fb_filled)
    return 0;
```

Следовательно, LCD способен удерживать предыдущую картинку без дополнительного blit и без вращения framebuffer ring.

---

## 4.5. Важнейшее условие для плавности Eco

Устранение повторного blit само по себе не гарантирует ровный 30 FPS.

Если ME иногда заканчивает через 12 мс, а иногда через 18 мс, немедленный показ первого доступного результата может давать интервалы:

```text
1, 3, 1, 3, 2, 2 VBlank
```

Средние 30 FPS сохранятся, плавность окажется плохой.

Я рекомендую зафиксировать в Eco единую фазу показа.

```text
Guest frame      N       N+1     N+2     N+3
Policy          DRAW     SKIP    DRAW    SKIP

Main            EMU      EMU     EMU     EMU
ME              RENDER N         RENDER N+2

LCD              HOLD     N       HOLD     N+2
```

Для ME-пути целевой latch выбирать на завершении второго guest-кадра пары.

Готовое изображение может быть подготовлено раньше. Его submit должен соответствовать выбранной фазе.

### Реализация

При входе в DRAW:

```text
Начать новую пару.
Зафиксировать image_seq.
Запустить обычный capture/post.
Не показывать текущую картинку раньше её целевого слота.
```

В SKIP:

```text
Неблокирующий retire.
Если новый результат готов — подготовить GE present.
Если ME занят — продолжить эмуляцию.
Перед целевым VBlank проверить результат ещё раз.
Выполнить ровно один submit.
```

Для Eco я бы временно выключил динамический переход в tier 1 same-frame, сохранив ранний GE flip в пределах выбранного слота.

Иначе `ll_own_posted()` в `pacing.c.inc.c:262–266` будет закономерно возвращать false на пропущенных итерациях, а `lat_wait_begin()` станет постоянно выводить систему из tier 1.

### Обработка опоздания

Если к deadline результат не готов:

1. Удержать текущий LCD framebuffer.
2. Отметить `deadline_miss`.
3. Немедленно запросить повышение частоты.
4. Сохранить ownership незавершённой команды.
5. Не заменять ещё не показанный готовый результат следующим без зарегистрированного решения о пропуске.

При исправном governor такие случаи должны быть редкими.

Существующий audio nudge сохраняется. Он добавляет редкий третий VBlank там, где этого требует разница частот GBA и LCD.

### Цена решения

Фиксированная фаза показа Eco может добавить до одного периода LCD относительно самого раннего возможного same-frame present.

Это компромисс между минимальной задержкой ввода и строгой стабильностью 1-of-2. Его нужно измерить отдельно. Требование 0,2 мс относится к дополнительной задержке механизма ожидания ME, а не к общей длительности конвейера отображения.

---

# 5. Новый governor — конкретная математическая модель

## 5.1. Какие старые правила удалить

В `gpsp/psp/clock_gov.h` заменить следующие решения:

```c
missed = drawn < frames;
```

```c
pace_slow =
    frames * 1000000ULL / elapsed_us < 57;
```

```c
eff_us = max(busy_us, 16500u);
```

```c
CLOCK_GOV_COOL_N = 12
```

В отдельности они создают ложные повышения, чрезмерный запас и слишком медленное снижение частоты.

Лестницу сохранить:

```c
static const int clock_gov_steps[] = {
    75, 100, 133, 166, 222, 266, 300, 333
};
```

---

## 5.2. Реальные бюджеты

Для планирования относительно LCD:

```c
#define GOV_VB_US          16683u
#define GOV_PAIR_US        33366u

#define GOV_WINDOW_US      250000u

#define GOV_DOWN_PCT       84u
#define GOV_HIGH_PCT       94u

#define GOV_DOWN_WINDOWS   3u
#define GOV_PROBE_MS       1000u
```

Для скорости эмуляции ориентироваться на исходные 59,7275 Hz и имеющийся audio pacer.

Использование 16 683 мкс для обычного LCD deadline даёт более строгую оценку, чем 16 743 мкс среднего GBA-кадра.

Параметры 84%, 94% и 750 мс — рекомендуемые начальные значения для hardware A/B, без претензии на уже доказанный оптимум.

---

## 5.3. Измеряем три составляющие

Для каждого guest-кадра:

```text
C = core_exclusive_us
G = gu_host_us
W = actual ME wait
F = прочая последовательная работа frontend
```

Вычисляем:

\[
A_i=C_i+G_i+F_i
\]

Здесь `F` получается из времени активной работы основного потока за итерацию после исключения уже измеренных компонентов и намеренного pacing wait.

`A_i` показывает работу, которую следует прогнозировать при изменении частоты.

Реальное исполнение основного потока с ожиданием:

\[
R_i=A_i+W_i
\]

Сохранить отдельно.

Для Performance:

\[
A_{perf}=P95(A_i)
\]

Для Eco:

\[
A_{eco}=P95(A_{draw}+A_{skip})
\]

Учитывать только завершённые пары.

Дополнительно контролировать максимальное время отдельного guest-кадра и состояние audio ring.

Пара из 21 мс DRAW и 9 мс SKIP потенциально укладывается в реальное время игры. Рассмотрение каждого из этих кадров как самостоятельной задачи с обязательным бюджетом 13 мс необоснованно вытесняет Eco на высокие частоты.

Однако длинный DRAW допустим только при сохранении нужной фазы вывода, своевременной обработке аудио и корректной работе механизма восстановления от overruns.

---

## 5.4. Учёт ME

Для каждого реально заказанного render:

```text
P = post timestamp
D = target latch deadline
B = последний busy
F = первое наблюдение done
L = резерв на GE blit и submit
```

Текущая функция `ll_need_us()` в `pacing.c.inc.c:173–182` уже оценивает резерв:

```c
g_ll_blit_ema +
4u * g_ll_blit_dev +
LAT_POLL_US +
g_ll_margin_us
```

с ограничением 800–8000 мкс.

Использовать эту оценку как основу. Если статистика blit отсутствует, начать с консервативного значения, например 2000 мкс.

Доступный бюджет ME:

\[
B_{ME}=D-P-L
\]

Границы затрат ME:

\[
M_{lo}=B-P
\]

\[
M_{hi}=F-P
\]

Для Performance дополнительно учитывать ограничение пропускной способности — в устойчивом режиме ME должен обслуживать одну задачу примерно за один guest-период.

Для Eco — одну примерно за два guest-периода.

Нельзя автоматически считать весь `GOV_PAIR_US` доступным ME. Команда публикуется после части работы Main на VCOUNT 160.

---

## 5.5. Прогноз на следующую ступень

Для начала использовать простую пропорциональную модель.

\[
r=\frac{f_{current}}{f_{candidate}}
\]

\[
\hat A=A\cdot r
\]

Для отдельного ME job:

\[
\hat P_{offset}=P_{offset}\cdot r
\]

\[
\hat M=M\cdot r
\]

\[
\hat L=L\cdot r
\]

Итого прогнозируемый критический путь от начала выбранного интервала:

\[
\hat T_{image}=
\hat P_{offset}+\hat M+\hat L
\]

Поскольку Main и ME работают параллельно:

\[
\hat T_{critical}=
\max(\hat A,\hat T_{image})
\]

Для вычисления прогнозов использовать соответствующие бюджеты Main и вывода. В Performance учитывать выбранный latency tier. В Eco — фиксированный целевой слот пары.

Применять целочисленное округление вверх:

```c
static uint32_t predict_us(uint32_t us,
                           uint32_t current,
                           uint32_t next)
{
    return (uint32_t)(
        ((uint64_t)us * current + next - 1u)
        / next);
}
```

Это начальная оценочная модель. Память, GE, PLL и bus имеют собственные зависимости от частоты, поэтому после накопления измерений на конкретной ступени фактический результат должен иметь приоритет над линейным прогнозом.

### Как поступать с неточным ME timing

Если:

```text
M_hi - M_lo <= 750 мкс
```

использовать `M_hi` для консервативного расчёта понижения.

При большем интервале неопределённости:

- не повышать частоту только по `M_hi`;
- учитывать реальные deadline misses;
- разрешать ограниченную пробу более низкой ступени, если Main имеет запас и аудио стабильно.

Иначе новый governor повторит старую проблему на играх с долгим непрерывным выполнением Main.

---

## 5.6. Точная политика повышения и понижения

### Понижение

Для перехода на одну ступень вниз необходимо:

```text
Три последовательных хороших окна по 250 мс.

Нет реальных deadline misses.

Нет новых audio underruns.

Нет переполнения audio ring.

Audio ring имеет достаточный резерв.

Прогноз Main на следующей ступени ≤ 84% бюджета.

Прогноз ME укладывается в доступный deadline
с учётом качества измерения.

Нет активного cooldown после неудачной пробы.
```

Для стандартного `RING_HIGH_WATER=4096` в качестве начального порога понижения:

```c
audio_safe =
    ring_min >= RING_HIGH_WATER / 2u;
```

Не применять это условие безоговорочно в начальном периоде после запуска, когда кольцо естественным образом ещё заполняется. До заполнения отслеживать факт реального голодания и устойчивость уровня.

### Повышение

Повышать частоту при:

- действительном пропуске выбранного LCD deadline;
- новом audio underrun после стартового периода;
- устойчивом превышении 94% доступного бюджета;
- повторяющемся исчерпании запаса на GE submit;
- положительном накоплении отставания guest clock.

При первом реальном промахе после понижения — немедленный возврат на последнюю подтверждённую безопасную ступень.

При серьёзной перегрузке:

\[
f_{required}=
\left\lceil
\frac{f_{current}\cdot T_{observed}}
{0.88\cdot Budget}
\right\rceil
\]

Затем выбрать ближайшую доступную ступень не ниже `f_required`.

Если измерение перегрузки ненадёжно, повысить на одну ступень.

Если в коротком интервале происходит два или более подтверждённых промаха либо audio starvation — использовать 333 MHz как аварийную ступень восстановления.

Проверку аварийного события выполнять каждый кадр. Не ждать закрытия 250-миллисекундного окна.

---

## 5.7. Защита от колебаний

В `clock_gov_t` добавить:

```c
typedef struct clock_gov_t
{
    int idx;
    int safe_idx;
    int held;

    unsigned good_windows;
    unsigned overload_windows;

    unsigned probe_until_us;
    unsigned retry_after_us;

    unsigned failed_probes;

} clock_gov_t;
```

После снижения:

```text
Войти в PROBE на 1000 мс.
```

При успешном завершении:

```text
safe_idx = idx
failed_probes = 0
```

При неудаче:

```text
idx = safe_idx
failed_probes++
```

Интервал до следующей пробы:

```c
retry_ms = 1000u <<
    min(failed_probes - 1u, 3u);
```

Получаются 1, 2, 4, 8 секунд.

При существенном изменении сцены допустимо сбрасывать cooldown после нескольких устойчиво лёгких окон.

Не сохранять навсегда высокий safe_idx от тяжёлого боя после возвращения в простую комнату.

---

## 5.8. Чего ожидать от этой политики

При запасе 84% обычный бюджет:

```text
16 683 × 0,84 = 14 014 мкс
```

Для Eco:

```text
33 366 × 0,84 = 28 027 мкс
```

Если Main при 333 MHz занимает в среднем 8 мс на guest-кадр:

| Новая частота | Линейный прогноз Main на кадр |
|---:|---:|
| 300 | 8,88 мс |
| 266 | 10,02 мс |
| 222 | 12,00 мс |
| 166 | 16,05 мс |
| 133 | 20,03 мс |
| 100 | 26,64 мс |
| 75 | 35,52 мс |

В этой ситуации первая реалистичная цель — 222 MHz.

Если Main занимает 6 мс при 333:

| Новая частота | Прогноз |
|---:|---:|
| 222 | 9,00 мс |
| 166 | 12,04 мс |
| 133 | 15,02 мс |
| 100 | 19,98 мс |

Здесь 166 MHz становится вполне разумной целью при условии достаточной скорости ME и GE.

**Без оптимизации самого исполнения игры нельзя рассчитывать на универсальные 75–133 MHz.**

---

# 6. Исправление 299 MHz и согласование реальной частоты

В `gpsp/psp/fe/pacing.d.inc.c:32–37`:

```c
if ((g_dfr_clk_n++ & 63u) == 0u)
    g_dfr_slow =
        scePowerGetCpuClockFrequency() < 300;
```

Реальная частота 299 MHz классифицируется как низкая, даже если governor запросил 300.

В `display.a.inc.c:209–213` уже есть:

```c
static inline int psp_clock_near(int a, int b)
{
    int d = a - b;
    return d >= -3 && d <= 3;
}
```

Минимальная замена:

```c
int actual = scePowerGetCpuClockFrequency();

g_dfr_slow =
    actual > 0 &&
    actual < 300 &&
    !psp_clock_near(actual, 300);
```

Эквивалентно для текущей лестницы:

```c
g_dfr_slow = actual > 0 && actual < 297;
```

Предпочитаю первый вариант с общей функцией классификации.

Обновлять DFR:

- непосредственно после `psp_clock_apply()`;
- непосредственно после успешного `psp_clock_auto_apply()`;
- после восстановления частоты после ROM boost;
- при resume;
- дополнительно каждые 64 итерации для обнаружения внешнего изменения CFW.

При ошибке чтения частоты сохранить последнюю достоверную классификацию.

### Исправление governor apply

Текущий `display.a.inc.c:340–352` не учитывает return code:

```c
(void)scePowerSetClockFrequency(...);
```

Нужен следующий контракт:

```c
rc = scePowerSetClockFrequency(
    target,
    target,
    target / 2);

actual = scePowerGetCpuClockFrequency();
bus    = scePowerGetBusClockFrequency();
```

Записывать requested, actual, bus, rc.

При подтверждённой частоте обновлять `idx`.

При несовпадении не считать переход успешно выполненным. Повторно проверить фактическую частоту на следующем безопасном шаге, затем при устойчивом отказе переходить в `held`.

Не пытаться бесконечно бороться с принудительной настройкой CFW.

Параметры вызова должны сохранять ограничения `cpu <= pll` и `bus*2 <= pll`, указанные в [PSPSDK Power Library](https://pspdev.github.io/pspsdk/psppower_8h.html).

---

# 7. Как сохранить layout.lock и FF mutants 12/12

Здесь есть несколько очень конкретных ловушек.

## 7.1. `run_ff_tests.py` извлекает текст, а не просто функции

В `gpsp/tools/run_ff_tests.py` проверяется:

```python
assert text + next_marker in plain
```

Извлекаемые функции:

| Регион | Следующий обязательный фрагмент |
|---|---|
| `ff:mer_retire_early_active` | `static __attribute__((noinline)) int mer_lowlat_active` |
| `ff:me_rend_present` | `/* Called from plat_video_frame` |
| `ff:me_rend_frame` | `/* FPS counter` |

В частности, `ff:me_rend_present` включает также `me_rend_retire_if_idle()`.

Нельзя вставить произвольный helper между концом extraction-региона и ожидаемым следующим комментарием.

Нельзя переименовывать эти функции или без проверки менять форму их атрибутов.

## 7.2. Сохранить FF-политику побитово там, где возможно

Не менять:

```text
ff:ffh_cadence
ff:mult_frames
psp/ff_gate.h
```

Не менять существующие условия multiplier и конфигурационные строки, используемые `MUTANTS`.

Особенно важно поведение из `tools/test_ff_pipeline.c:304–315`.

Для multiplier 3x тест специально требует:

```c
assert(blits == 2);
```

Глобальный запрет повторного blit сломает этот сценарий.

Дополнительная защита должна включаться только для Eco.

## 7.3. Существующая потенциальная проблема lowlat-теста

При повторной проверке нашёл несоответствие.

`psp/fe/merend.d.inc.c:557–558`:

```c
g_fps_drawn++;
g_perf_drawn++;
```

В `gpsp/tools/test_ff_pipeline.c:22` объявлены обе переменные.

В `gpsp/tools/test_lowlat_policy.c:195–198` объявлена:

```c
static unsigned g_fps_drawn;
```

Объявление `g_perf_drawn` в этой модели я не обнаружил.

При этом `tools/tests/test_lowlat_policy.py:35–38` извлекает реальный `me_rend_retire_if_idle()`.

По исходникам это выглядит как уже существующая потенциальная ошибка компиляции lowlat harness.

В рамках READ-ONLY я её не проверял запуском.

**Первое действие будущего implementation agent — зафиксировать baseline обоих тестовых наборов до изменения production-кода.**

При подтверждении ошибки синхронизировать тестовую модель с существующими счётчиками.

## 7.4. Как вводить новые зависимости

Лучший вариант — небольшой header с чистыми функциями политики:

```text
gpsp/psp/eco_policy.h
```

Например:

```c
static inline int eco_skip_no_wait(
    int eco_active,
    int skip_this,
    int emulated)
{
    return eco_active && skip_this && !emulated;
}
```

Header подключается production frontend и тестовыми моделями.

В моделях объявляются соответствующие состояния. По умолчанию `eco_active=0`, затем добавляются новые сценарии Eco.

Не использовать условные `#ifdef` для отключения production-политики внутри host tests. Они должны проверять настоящий алгоритм.

В `tools/tests/test_lowlat_policy.py:95–136` также находятся собственные текстовые mutant anchors. Сохранить их либо целенаправленно адаптировать тест вместе с изменением политики, сохраняя способность мутанта обнаруживать регрессию.

## 7.5. Layout

В `gpsp/tools/layout/layout.lock`:

| Параметр | Release | Lab |
|---|---:|---:|
| `frame_loop` size | 22 992 B | 23 832 B |
| `frame_loop` pin | `0x089324e8` | `0x08933cd4` |

Размер и положение отдельных функций являются частью проверяемого результата.

Рекомендую вынести тяжёлую логику из `frame_loop`:

```c
static __attribute__((
    noinline,
    section(".text.sorted.fe_perf")
))
void perf_osd_update(unsigned now);
```

То же для:

```text
perf_log_flush
perf_snapshot_close
clock_gov_window_tick
clock_gov_evaluate
eco_transition
```

Микроскопические функции, не требующие отдельного символа, можно оформить как `always_inline` после проверки compiled size.

В `tools/refactor/ci_greps.py:379–390` правило R6 допускает определённые формы `always_inline` и `noinline + section`.

Размещение больших массивов telemetry в `.sbss` исключить. Крупный RAM ring должен располагаться отдельно, без расходования малого GP-relative пространства.

Гарантировать неизменность `layout.lock` по одному чтению C-кода невозможно. GCC может изменить register allocation, размер пролога, `.part.0` и inlining соседних функций.

Правильный критерий реализации — сохранение pinning, проверка обеих flavours и контролируемое обновление допустимых размеров через штатные инструменты, если оно потребуется. Никаких ручных исправлений lock ради прохождения проверки.

---

# 8. Шаг 4 — первый удар по производительности ME

## Однозначный выбор

**Первым я бы реализовал устранение заведомо ненужного `stacked + merge_blend` в `video.cc::render_w_effects()`.**

Причём расширил бы первоначальную идею проверки `BLDALPHA`.

При повторном изучении `video.cc` и данных Mario Kart обнаружился более интересный случай — активный BLDCNT может ссылаться на первый целевой BG, который в текущем режиме вообще не существует.

Это позволяет исключать целый проход композиции.

## 8.1. Сравнение кандидатов

| Оптимизация | Потенциал на Mario Kart | Потенциал на Golden Sun | Риск пикселей | Риск I-cache |
|---|---|---|---|---|
| No-op alpha + проверка доступности targets | Средний–высокий | Средний, зависит от эффектов | Низкий при консервативной проверке | Низкий |
| Кэш tile row affine | Высокий при хорошей локальности | Средний–высокий | Средний | Высокий из-за шаблонов |
| Переработка интервалов окон | Средний | Высокий | Высокий | Средний |
| Dirty union после GE | Почти нулевой в непрерывной гонке | Зависит от переключений | Средний | Низкий |

Гарантированного положительного выигрыша в миллисекундах для двух игр без дополнительного профиля нет.

У первого варианта лучшее соотношение потенциального результата к риску ошибки и объёму нового кода.

---

## 8.2. Где сейчас теряется время

`gpsp/video.cc:2571–2586`:

```cpp
bool some_1st_tgt =
    (read_ioreg(REG_BLDCNT) & 0x003F) != 0;

bool some_2nd_tgt =
    (read_ioreg(REG_BLDCNT) & 0x3F00) != 0;

bool non_trns_tgt =
    (read_ioreg(REG_BLDALPHA) & 0x1F1F) != 0x001F;

if (some_1st_tgt &&
    some_2nd_tgt &&
    non_trns_tgt)
{
    u32 tmp_buf[240];

    renderers->stacked(...);

    merge_blend(...);

    return;
}
```

Здесь две независимые проблемы.

### Проблема A. Неполное распознавание no-op alpha

Коэффициенты GBA ограничиваются 16.

```text
EVA = min(16, BLDALPHA & 31)
EVB = min(16, (BLDALPHA >> 8) & 31)
```

При:

```text
EVA >= 16
EVB == 0
```

результат alpha blending совпадает с верхним пикселем.

Текущая проверка распознаёт только:

```text
0x001F
```

Но эквивалентны все значения:

```text
0x0010
0x0011
0x0012
...
0x001F
```

Для примера:

\[
\frac{Color_A\cdot16+Color_B\cdot0}{16}=Color_A
\]

Значит, если исключены особенности ST OBJ, можно сразу использовать `fullcolor`.

### Проблема B. BLDCNT может ссылаться на отсутствующие слои

Текущая проверка смотрит на сами значения битов BLDCNT.

Однако в `video.cc:2879–2888` уже есть таблица:

```cpp
static const u8 active_layers[] = {
    0x1F,  // Mode 0
    0x17,  // Mode 1
    0x1C,  // Mode 2
    0x14,  // Mode 3
    0x14,  // Mode 4
    0x14,  // Mode 5
    0,
    0,
};
```

В `video.cc:3539` эта таблица применяется при построении реального порядка слоёв:

```cpp
order_layers(
    (dispcnt >> 8) & active_layers[video_mode],
    vcount);
```

Следовательно, вычисление доступности alpha targets можно сделать существенно точнее.

---

## 8.3. Почему это особенно интересно для Mario Kart

В 69 из 75 характерных окон отказа:

```text
ge_bldc = 0x004A2C42
```

Нижние 16 бит:

```text
BLDCNT = 0x2C42
```

Расшифровка:

```text
Effect       = Alpha blending
First target = BG1
Second       = BG2, BG3, backdrop
```

В Mode 2 доступны:

```text
BG2
BG3
OBJ
Backdrop
```

BG1 отсутствует.

Если реальная покадровая трасса подтвердит, что на соответствующих строках Mode 2 сохраняется именно этот BLDCNT, обычный alpha blending на этих строках физически не может сработать.

Текущий код всё равно способен выбрать `renderers->stacked()` с последующим `merge_blend()`.

Это особенно дорого для перспективного affine-пола.

Сам CSV содержит первое зарегистрированное значение BLDCNT и номер строки. Он не доказывает, что значение сохраняется на всём участке дороги. Поэтому необходим счётчик реально устранённых span-пикселей.

---

## 8.4. Конкретная реализация первого патча

Изменять только диспетчер эффекта `render_w_effects()`.

Не трогать шаблоны:

```text
render_affine_background
render_scanline_text_fast
render_object
rend_pix_8bpp
merge_blend
```

Под `ME_PRX_BUILD` добавить небольшой чистый helper.

Поскольку `active_layers[]` сейчас определён ниже `render_w_effects`, нужно либо перенести единственное существующее определение выше, либо передать уже вычисленную маску через доступный общий helper. Не создавать две расходящиеся таблицы семантики режимов.

Пример логики:

```cpp
static inline bool me_alpha_proven_noop(
    u32 dispcnt,
    u32 enable_flags,
    u32 bldcnt,
    u32 bldalpha,
    bool obj_blend)
{
    if (obj_blend)
        return false;

    const u32 mode = dispcnt & 7u;

    /* Первая версия только для tile modes. */
    if (mode > 2u)
        return false;

    const u32 eva = bldalpha & 31u;
    const u32 evb = (bldalpha >> 8) & 31u;

    if (eva >= 16u && evb == 0u)
        return true;

    const u32 visible =
        ((dispcnt >> 8) & 0x1Fu) &
        active_layers[mode] &
        (enable_flags & 0x1Fu);

    const u32 first =
        bldcnt & 0x1Fu;

    const u32 second =
        (bldcnt >> 8) & 0x3Fu;

    if (!(first & visible))
        return true;

    const u32 possible_second =
        visible | 0x20u;

    if (!(second & possible_second))
        return true;

    return false;
}
```

`0x20` в `possible_second` сохраняет backdrop как потенциальную подложку.

Backdrop в роли единственного первого target не способен иметь ещё один слой под собой для обычного alpha blending.

Встраивание:

```cpp
case COL_EFFECT_BLEND:
{
#ifdef ME_PRX_BUILD
    if (me_alpha_proven_noop(
            read_ioreg(REG_DISPCNT),
            enable_flags,
            bldcnt,
            read_ioreg(REG_BLDALPHA),
            obj_blend))
    {
        renderers->fullcolor(
            start,
            end,
            scanline,
            enable_flags);

        return;
    }
#endif

    /* Весь старый путь остаётся здесь. */
}
```

Этот патч должен выполняться только внутри уже выбранного `COL_EFFECT_BLEND`.

Не применять его к brighten/darken.

### Почему первая версия исключает ST OBJ

В `video.cc:2247–2254`:

```cpp
bool force_blend =
    (p0 & 0x04000800) == 0x04000800;
```

ST OBJ имеет отдельную семантику и может инициировать смешивание независимо от обычных first-target условий.

В `video.cc:2595–2602` существует отдельный fallback:

```cpp
merge_blend<OBJ_BLEND, true>(...);
```

Поэтому при `obj_blend=true` в первой поставке сохраняется весь старый путь.

Это консервативное ограничение можно ослабить в дальнейшем после отдельного доказательства применимости для ST OBJ.

---

## 8.5. Откуда берётся выигрыш

Для полного scanline с 240 пикселями:

```text
tmp_buf[240] × 4 B = 960 B
```

При `stacked` происходят:

1. Запись промежуточной 32-битной композиции.
2. Дополнительные чтения предыдущих пикселей при композиции слоёв.
3. Повторное чтение 32-битного буфера.
4. Извлечение флагов alpha.
5. Проверка forced blend и targets.
6. Обращения к палитре.
7. Запись финального RGB565.

При `fullcolor` значительная часть этой работы исчезает.

Если исключить лишний проход на 86 полных строках:

\[
86\times240=20\,640\ \text{пикселей}
\]

Только устранение одного промежуточного write + read потока соответствует:

\[
20\,640\times8=165\,120\ \text{байт}
\]

Это объём операций с промежуточными данными, а не гарантированное количество устранённых обращений к внешней RAM. Значительная часть могла обслуживаться D-cache.

Дополнительно сокращаются инструкции и конкуренция за cache lines.

При 222 MHz:

| Экономия тактов на устранённый пиксель | Выигрыш на 20 640 пикселях |
|---:|---:|
| 10 | 0,93 мс |
| 20 | 1,86 мс |
| 30 | 2,79 мс |
| 40 | 3,72 мс |

Это расчёт чувствительности. Реальную экономию тактов нужно измерить.

Если оптимизация срабатывает только на 10% пикселей, итоговый выигрыш будет значительно меньше.

---

## 8.6. Почему я пока откладываю affine tile-row cache

В `video.cc:860–870`:

```cpp
u32 mapoff =
    (px / 8) +
    ((py / 8) << map_pitch);

const u8 *tile_ptr =
    &tile_base[map_base[mapoff] * 64];

return tile_ptr[
    (px % 8) +
    ((py % 8) * 8)];
```

Здесь действительно есть зависимая цепочка обращений:

```text
coordinate
    ↓
map entry
    ↓
tile address
    ↓
pixel
```

Однако `render_affine_background` в `video.cc:915–1062` является шаблоном с параметрами:

```cpp
dtype
rdtype
isbase
wrap
rotate
mosaic
```

При добавлении условий кэширования внутрь каждого pixel loop новый код размножится по нескольким специализациям.

Это создаёт риск:

- дополнительных ветвлений на каждом пикселе;
- роста register pressure;
- spill в стек;
- ухудшения I-cache;
- проигрыша на строках с высоким `dx` или `dy`;
- неправильной обработки отрицательных координат и wrap.

Кроме того, при вращении `py` может меняться почти на каждом пикселе.

Поэтому именно tile-row cache не имеет гарантированного преимущества.

Если no-op alpha не даст достаточного результата, следующей оптимизацией я бы выбрал **специализированную обработку непрерывных участков внутри одного affine tile** для наиболее частого сочетания режимов, установленного профилем.

Начинать следует с одной доказанно горячей специализации.

---

## 8.7. Почему dirty union тоже откладывается

После GE сейчас выставляется `g_mer_full_copy=1`.

На первом последующем software render копируется полная VRAM.

Это действительно можно устранить.

Но в гонке Mario Kart, где почти всё время работает ME, переходы GE→ME редки. Непрерывная последовательность ME уже использует dirty map.

Следовательно, такая оптимизация почти не влияет на основную стоимость текущего bottleneck Mario Kart.

В Golden Sun возможна большая польза, особенно на переходах между сценами.

Сложность заключается в том, что текущий `vram_clean` одновременно связан с capture, mid-frame log и ME mirror.

При неправильном объединении карт легко получить редкие визуальные ошибки, проявляющиеся спустя несколько кадров.

Я бы оставил dirty union следующим самостоятельным патчем после измерения количества фактических переходов:

```text
ge_to_me_transitions
full_copy_count
dirty_pages_at_transition
full_copy_us
```

---

# 9. Как доказать результат оптимизации ME

## 9.1. Минимальные диагностические счётчики

В `video_prof.h` уже существуют:

```text
VP_C_EFF_BLEND
VP_C_OBJBLEND
VP_C_AFF_PX
VP_C_MERGE_PX
VP_C_BRIGHT_PX
```

Добавить диагностические показатели:

```text
alpha_candidate_px
alpha_noop_coeff_px
alpha_noop_first_px
alpha_noop_second_px
alpha_rejected_st_px
alpha_saved_px
```

Считать на уровне span:

```c
counter += end - start;
```

Не увеличивать счётчик внутри каждого пикселя.

Для диагностики различать причины срабатывания, чтобы один span учитывался один раз.

На ME не записывать каждый счётчик в uncached mailbox при каждой строке. Собирать в локальной кэшируемой структуре и публиковать агрегат после завершения render в диагностической конфигурации.

## 9.2. Метрика применимости

\[
Coverage_{noop}=
\frac{alpha\_saved\_px}
{alpha\_candidate\_px}
\]

Дополнительно:

\[
FrameCoverage=
\frac{alpha\_saved\_px}
{240\cdot160\cdot render\_frames}
\]

Второй показатель показывает количество сэкономленных проходов в эквиваленте полноэкранных пикселей. При повторных проходах OBJ window возможны значения выше 100%.

### Критерии продолжения

| Результат | Решение |
|---|---|
| Сэкономлено менее 5% полноэкранного эквивалента | Не ожидать прорыва, переходить к affine |
| 5–20% | Проверить hardware A/B и размер `.text` |
| 20–40% | Перспективный устойчивый выигрыш |
| Более 40% | Высокий приоритет для дальнейшего расширения |

Это пороги принятия инженерного решения, не утверждение о текущих играх.

## 9.3. Проверка точности

Обязательные случаи:

- Mode 0, 1, 2;
- EVA 0, 1, 15, 16, 17, 31;
- EVB 0, 1, 8, 16, 31;
- BG1 как first target в Mode 2;
- BG3 как first target в Mode 1;
- отключённый слой через DISPCNT;
- отключённый слой через WININ/WINOUT;
- backdrop как second target;
- backdrop как единственный first target;
- ST OBJ;
- OBJ window;
- mosaic;
- смена режима между строками;
- изменение BLDALPHA по HBlank;
- Golden Sun magic/text;
- Mario Kart race.

Сравнение — побитовый 1x framebuffer до EPX, затем отдельная проверка 2x.

Для первой поставки допустимое количество различающихся пикселей относительно прежнего корректного software-пути:

**0.**

---

# 10. Финальная последовательность передачи implementation agent

Я бы разделил первоначальные четыре шага на небольшие поставки. Это позволит локализовать регрессии без одновременного изменения timing, ABI и PPU.

| Поставка | Задача | Критерий приёмки |
|---|---|---|
| **1A** | Baseline тестовых моделей, исправление источника FPS, монотонные счётчики | Нет ложного `+1`, OSD и CSV независимы |
| **1B** | Раздельный учёт core, GU, wait и наблюдения ME | Вложенный GU учитывается один раз |
| **1C** | RAM ring и компактный OSD | Нет ежесекундного Memory Stick I/O, обновление 2 Hz |
| **2A** | Mailbox v4 и согласование PRX | Несовместимая пара безопасно отклоняется |
| **2B** | Invalidate-before-read, snapshot, explicit refusal, commit stage | `0x81→0x01` и все отрицательные тесты проходят |
| **2C** | Отдельное закрытие обнаруженного в предыдущем аудите риска `SMC_REUSE_MODE=3` | `sitebad=0`, отсутствие покадровых расхождений twin |
| **3A** | Исправление чётности Eco и удаление wait на skip | Ноль ложных drops и блокировок на skip |
| **3B** | Удаление повторных blit, фиксированная фаза Eco | Строгая последовательность выбранных guest frames |
| **3C** | Adaptive governor, DFR 299 MHz, audio protection | Устойчивые снижения частоты без дополнительных deadline misses |
| **3D** | Проверка низкочастотного ME polling | Период запуска задачи укладывается в аппаратно проверенные требования |
| **4A** | ME alpha no-op по коэффициентам и реально доступным слоям | Ноль pixel mismatches, измеренный выигрыш на целевых сценах |

Для каждой поставки, затрагивающей соответствующие механизмы, будущему агенту необходимо проверить:

```text
layout.lock release
layout.lock lab
abi_asserts / weaknm
ci_greps.py --rules R6
frame parity
run_ff_tests.py — 12/12 mutants
test_lowlat_policy.py
test_clock_gov.c
ME module twin
PSP-1000 boot heap floor
```

`test_clock_gov.c` содержит проверки старой политики из 12 окон. При осознанной смене математической модели эти проверки следует заменить эквивалентными тестами новой политики, сохранив проверку безопасности лестницы, hysteresis и отсутствия oscillation.

---

# 11. Мой итоговый прогноз

После реализации только Шагов 1–3 я бы поставил следующие цели для аппаратной валидации.

| Игра | Performance | Eco |
|---|---|---|
| Pokémon Emerald | Проверить 166–222 MHz | Проверить 133–166 MHz |
| Metroid Fusion, лёгкие комнаты | 222 MHz | Проверить 166 MHz |
| Metroid Fusion, тяжёлый raster | 266–333 MHz | Проверить 222–266 MHz |
| Mario Kart, гонка | 266–333 MHz | Проверить 222–266 MHz |
| Golden Sun, бои | 266–333 MHz | Проверить 222–266 MHz |
| DRIV3R | 266–300 MHz | Проверить 222–266 MHz |
| Doom II | 300–333 MHz | Проверить 266–333 MHz |
| Payback | Требуется отдельная переработка SMC | Требуется отдельная переработка SMC |

Это инженерные цели экспериментов. Текущий журнал недостаточен для гарантии этих частот, особенно для Emerald на 133 MHz.

После Шага 4A появится основание пересмотреть частоты Mario Kart и Golden Sun, если подтвердится значительное количество заведомо ненужных software blending passes.

**Самое важное решение для проекта сейчас — исправить обратную связь между реальной работой процессоров, готовностью изображения и governor.** Именно она определяет, сумеет ли каждая последующая оптимизация ME, GE или dynarec превратиться в более низкую частоту и реальную экономию батареи.
