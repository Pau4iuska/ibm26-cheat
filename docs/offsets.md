# RVA и как их искать заново

Все числа в `src/offsets.h` — это **RVA**, то есть смещение тела метода или
поля от базы `GameAssembly.dll`. В рантайме DLL прибавляет к ним базу модуля:

```cpp
uintptr_t addr = (uintptr_t)g_ga + OFF_SAVE_MATCH;
```

## Привязка к билду

```
International Basketball Manager 26  v1.1.1
GameAssembly.dll  50 258 432 байт
```

Любое обновление игры (или «проверка целостности» в Steam) заменяет файл,
RVA съезжают, и DLL на установке пишет в лог:

```
INSTALL 0x... unexpected bytes
```

Это не поломка чита, это защита от записи в случайный код. Обнови `offsets.h`.

## Порядок поиска

1. **Дамп il2cpp.** Il2CppDumper по `GameAssembly.dll` + `global-metadata.dat`
   даёт классы, поля и RVA методов. Нужны:
   - `SIMULATOR_LINKER.SaveMatch(bool)`, `GetMatch`, `HasMatchEnded`;
   - `clsPartido.GetPuntosLocal()`, `clsEquipo.GetJugadores_List(bool)`;
   - `UIPart_Simulator_Partido_Info.OnMatchQuarterEnd`;
   - `clsPartido`, `clsEquipo`, `clsJugador`, `clsEstadistica` — раскладка полей.
2. **Вызовы, а не методы.** Хуки ставятся на `call` в конкретном месте, потому
   что перехват самого метода дергается из десятка мест. Ищи в дизассемблере
   (RVA-aware, база = 0) `E8` с целью на `GetPuntosLocal` внутри
   `OnMatchQuarterEnd` — это и есть `OFF_QUARTER_POINTS_CALL`, а
   `OFF_QUARTER_POINTS_NEXT` = адрес сразу после `call` (5 байт).
3. **Проверка байтов.** В `InstallCallSite` сверяются оригинальные 5 байт
   `E8 rel32`. Если они не совпали — RVA устарел.
4. **Поля.** Смещения `clsEstadistica` (`0x30` минуты, `0x34..0x48` броски,
   `0x4C..0x6C` подборы/передачи/перехваты/потери/блоки/фолы) берутся из дампа.
   `clsJugador.nEstadistica` — указатель на класс, а не встроенная структура.
5. **Статика линкера.** `OFF_LINKER_CLASS` — адрес ячейки, где лежит
   `Il2CppClass*` для `SIMULATOR_LINKER`. Через неё читаются статические поля:
   `+0xB8` → блок статики, `+0x38` индекс четверти, `+0x4C` число четвертей.

## Что не надо трогать

- `OFF_SET_MATCH_RESULT` — резервный путь (`SetMatchResult`), он кормит только
  таблицы фаз, счёт на табло идёт из модели.
- `OFF_POINTS` (`CStats_match_bplayer._points`) — то, что пишется в БД
  `stats_match`; при расхождении с моделью протокол и табло разъезжаются.

## Быстрая проверка после правки

```
src\build.bat
```

Скопировать `ibm26_cheat.dll` рядом с игрой, запустить через `IBM26_Cheat.exe`
и посмотреть `%USERPROFILE%\Documents\IBM2026-tools\cheat_log.txt`:

```
INSTALL 0x7cc834 call-site ok
INSTALL 0x5e264c call-site ok
...
```

Если все строки `ok` — хуки встали.
