# IBM 26 cheat panel

Trainer / memory editor for **International Basketball Manager 26** (Unity, il2cpp).
Ships as an injected DLL plus a small desktop panel with two tabs: match score and
save editing.

Тестировано на **v1.1.1** (Steam / repack). После обновления игры RVA меняются —
см. `docs/offsets.md`.

![match tab](docs/img/match.png)

## Что умеет

**Матч**

- итоговый счёт своей команды и соперника;
- полная строка статов на каждого игрока ротации: очки, подборы, передачи,
  перехваты, блоки, потери, фолы, минуты;
- значения можно вбить **до матча** — DLL применит их в конце (живой матч или
  мгновенная симуляция);
- пустые поля не превращаются в нули: остаток очков раздаётся по тому, как
  игрок сыграл в симуляции, каждому минимум 2;
- четверти считает сама игра (разница между концом текущей и прошлой), поэтому
  «ход матча» и итоговый протокол всегда сходятся;
- ничья на сирене ломается +1 очком лучшему снайперу, без овертайма.

**Менеджер**

- деньги клуба: `budget`, трансферы, зарплаты, резервы — пресет 10^12;
- выносливость / лечение травм / мораль на весь состав;
- 16 скиллов каждому игроку (0..99), «99 всё» и «99 всем»;
- продление контрактов на +5 сезонов;
- турнирная таблица `competition_phase_team`: победы, поражения, место, очки;
- запись сейва с бэкапом `backup_*.ibm` и откатом.

![manager tab](docs/img/manager.png)

## Как это работает

Счёт в игре не хранится одной цифрой. Игра считает его из модели симулятора:
`clsPartido` → `clsEquipo` → `clsJugador.nEstadistica`, а очки игрока — это
`canastas1 + 2*canastas2 + 3*canastas3`. Поэтому чит не «рисует» цифру на табло,
а переписывает броски и статы в модели, из которой потом собираются и табло,
и протокол, и сейв.

Хуки (call-site стабы, без глобальных перехватов):

| адрес | что перехвачено |
|---|---|
| `0x7CC834` | `OnMatchQuarterEnd` → `GetPuntosLocal` (счёт на табло по четвертям) |
| `0x5E264C` | живой матч → `SaveMatch(false)` (запись протокола) |
| `0x555DEB` | `PlayMatchAuto` → `SaveMatch(false)` (мгновенная симуляция) |
| `0x5CEA30` | `SetMatchResult` — резервный путь |

План по четвертям строится заранее (≈25% на четверть с небольшим разбросом),
хранится как накопительные суммы, а игра сама вычитает прошлую четверть —
отсюда логичные цифры в «Ходе матча».

## Установка

1. Скопировать `ibm26_cheat.dll` и `IBM26_Cheat.exe` в папку с `IBM 2026.exe`.
2. Запускать игру **через `IBM26_Cheat.exe`** (или ярлык на него). Обычный
   запуск из Steam DLL не загрузит.
3. Рядом с лаунчером (или в `Documents\IBM2026-tools\`) положить
   `ibm26_score_gui.pyw` — окно откроется само. Нужен Python 3.10+ с tkinter.

Лаунчер сам подтягивает свежую DLL из `Documents\IBM2026-tools\score_cheat`,
если она там есть.

## Конфиг

`%USERPROFILE%\Documents\IBM2026-tools\match_cheat.txt` — его пишет окно,
читает DLL:

```
armed=1
ts=1796224549
team=3209
mine=100
opp=88
roster=45628,59777,...
p=45628:30:9:7:2:1:3:4:34
p=59777:22
```

`p=<id>:<pts>:<reb>:<ast>:<stl>:<blk>:<to>:<pf>:<min>`, пустое поле = «как
сыграет». `armed=1` живёт 6 часов и гасится после первого применения.

Лог: `%USERPROFILE%\Documents\IBM2026-tools\cheat_log.txt`.

## Сборка

```
src\build.bat
```

MSVC 2022 (x64). `build.bat` сам находит Visual Studio через `vswhere`.
На выходе `ibm26_cheat.dll` (инжектится в игру) и `IBM26_Cheat.exe`
(лончер + инжектор).

## Структура

```
src/ibm26_cheat.cpp   DLL: хуки, парсинг конфига, перезапись модели
src/offsets.h         RVA под конкретный билд игры
src/launcher.cpp      лончер: старт игры + инжект + запуск окна
src/build.bat         сборка MSVC
gui/ibm26_score_gui.pyw  окно (tkinter): матч + менеджер
docs/HOWTO-ru.md      подробная инструкция
docs/offsets.md       как искать RVA после обновления игры
```

## Совместимость

Только одиночная игра. Anti-cheat тут нет, но и сетевых матчей тоже.
Steam «проверка целостности» вернёт оригинальный `GameAssembly.dll` и сотрёт
патчи — просто запусти лончер заново после переустановки чита.

## Лицензия

MIT, см. `LICENSE`.

---

### English

Injects a DLL into IBM 26 and rewrites the simulator model at quarter end /
save time, so the scoreboard, box score and saved match all show the configured
numbers. Includes a tkinter panel for per-player stat lines and save editing
(money, stamina, skills, contracts, standings). Offsets are for game build
v1.1.1. MIT licensed.
