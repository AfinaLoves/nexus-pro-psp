# Nexus Pro v4 · Mod Pack для PSP

> **Официальный трейлер (1080p60, реальная PSP):** https://youtu.be/b0hDoyht7Og  
> **Скачать (установка в 1 клик):** [GitHub Releases](https://github.com/AfinaLoves/nexus-pro-psp/releases)

## Какую версию скачать

| Твоя PSP или установленная версия | Скачать |
| --- | --- |
| PSP-3000 **04g** | [RC2a Universal · полная сборка](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal.zip) · автоматический запуск Game Check |
| PSP-3000 **09g** | [RC2a Universal · полная сборка](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal.zip) · прежний алгоритм калибровки |
| Другие ревизии или ревизия неизвестна | [Основной релиз v4.0](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0) · [RC1 с правками калибровки и ARK-5](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0.1-rc1) |
| Уже стоит 04g Game Check 1 или Universal RC2 | [Обновить только ядро до RC2a](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal_CoreOnly.zip) |

**[RC2a — предварительная версия](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0.1-rc2a).** Для 04g и 09g нужен один архив. NexusCalV2 определит плату автоматически. По одной надписи PSP-3000 ревизию определить нельзя. Перед установкой сохрани копию файлов и прочитай README_INSTALL.txt. При разгоне возможны зависания и перезагрузки.

## Архитектура: ядро и выгружаемые подплагины

`nexus_core.prx` держит в памяти только критичную базу (разгон CPU/BUS и термозащита, рендер меню/HUD, яркость 11 шагов, 30-шаговая громкость с подавлением Sony OSD, FPS Unlock и менеджер модулей с `NexusBridge v2` / `NexusRuntime`).

Тяжёлые и опциональные функции вынесены в **15 внешних `.prx` подплагинов** в `seplugins/nexus_mods/`. Когда подплагин выключен в `nexus_mods.ini`, он не загружается в ОЗУ и не держит хуки или буферы в памяти и на шине PSP.

## Установка

1. Скопируйте содержимое `seplugins/` на носитель PSP (`ms0:` или `ef0:` на PSP Go). Обновляйте **ядро и подплагины вместе**.
2. В `VSH.TXT` и `GAME.TXT` (или `PLUGINS.TXT` для ARK-4/5) включите только `ms0:/seplugins/nexus_core.prx 1`. Подплагины из `nexus_mods/` запускает само ядро.
3. Откройте меню сочетанием **L + R + SELECT**, перейдите в **MODS**.
   - **X** на строке подплагина мгновенно загружает или выгружает `.prx` без перезагрузки.
   - **TRIANGLE** включает или выключает автозапуск модуля (`[A]`) и сохраняет выбор в `nexus_mods.ini`.
   - **SQUARE** открывает панель настроек запущенного подплагина.
   - Вверх/вниз выбирают строку, влево/вправо меняют значение, **X** применяет действие, **O** возвращает назад.
4. В `seplugins/nexus_mods.ini` по умолчанию включены 4 модуля (`ambient_fx=1`, `nexus_bgm=1`, `nexus_shaders=1`, `nexus_saves=1`), остальные 11 выключены (`=0`).

Ядро экспортирует 6 NID `NexusBridge v2` и два сервиса `NexusRuntime`:
- `NexusRuntime v1` (`0x3FB5A879`): `game_id`, `paused`, `push_pad`, `set_io`, `set_probe`.
- `NexusRuntime v2` (`0x85ABFB55`): расширяет контракт без поломки v1-модулей (`set_audio`, `get_audio_meta`, `set_ctrl_filter`, `set_shader`, `alloc_p2`, `free_p2`, `get_lang`, `get_storage`).
Все сисколл-адаптеры живут в резидентном ядре и защищены барьером `hot_reload_enter()/leave()`. При выгрузке подплагина ядро автоматически снимает его патчи и освобождает слот (доступно до 24 мест).

## Подплагины

| PRX | Режим | Использование |
|---|---|---|
| ambient_fx | VSH, вручную GAME | Обои и частицы. BMP 480x272 и эффекты экрана. |
| nexus_audio3d | GAME | Q15 Spatial Audio (Headphones, Wide Speakers, Concert Hall, Night Boost) + мост к `pspcap.prx`. Включается и выгружается без перезагрузки. |
| nexus_shaders | GAME | 7 аппаратных GE пост-шейдеров и сглаживание (P2-буферы выделяются только при загрузке и освобождаются после `sceGeListSync`). |
| nexus_saves | GAME | Smart Save Manager: фоновый CRC-мониторинг сохранений в 3 слота с откатом из панели. |
| nexus_macro | GAME | Macro Forge: 4 слота комбо-макросов в `nexus_macros.bin`, инъекция через `ctrl_filter` с отменой по любой кнопке. |
| nexus_bgm | GAME | Фоновый плеер из `/MUSIC/` (WAV / MP3 при наличии `sceMp3` и канала). |
| nexus_cloud | VSH | HTTP-сервер на TCP 8080 (загрузка картинок, приём BMP для AmbientFX, TAR-бэкап сейвов). |
| nexus_xmb | VSH | Файловый менеджер корня, `PSP/GAME`, `ISO` и просмотр INI. |
| nexus_fastio | GAME, 64 МБ | Кэш чтения `disc0`/`umd0` с LRU в P8/P9 и упреждением 16/32/64 КиБ. |
| nexus_tex | GAME | Подмена текстур/ресурсов `disc0:` из `/seplugins/nexus_mods/tex/<GAME_ID>/`. |
| nexus_net | GAME и VSH | Мониторинг Ad-Hoc группы до 16 пиров, тест потерь PDP на порту 27313 и уровень Wi-Fi. |
| nexus_joy | GAME | Внешний геймпад с ПК по UDP (порт 27312) или USBHostFS (`subplugins/nexus_joy/send_pad.py`). |
| nexus_state | GAME, 64 МБ | Экспериментальный диагностический LZ4-снимок в `/seplugins/states/<GAME_ID>.nxst`. |
| nexus_compat | GAME | Подсказки совместимости по 18 GameID (Peace Walker, God of War, GTA). |
| nexus_dev | GAME | Профилировщик памяти P1/P2/P6/P8, до 128 потоков, время кадра/GE и 60Hz-кандидаты. |

## Сборка и контроль

Из корня в MSYS2 с PSPSDK в `C:/pspdev` и Clang в `C:/msys64/clang64/bin`:

```bash
bash build.sh -j6 all
bash tests/run_host_tests.sh
python tests/check_prx.py
```

Проверены: чистая сборка PSPSDK (`COP1=0` во всех `.text`), 26 host-тестов под ASan и UBSan (12 тестов ядра + 14 unit-тестов подплагинов), таблица экспортов `NexusBridge`/`NexusRuntime v1+v2` и импорты CFW.

## Размеры в байтах

| Модуль | PRX | .bss |
|---|---:|---:|
| nexus_core | 223254 | 43104 |
| ambient_fx | 12810 | 508 |
| nexus_bgm | 12690 | 116 |
| nexus_cloud | 23278 | 192 |
| nexus_xmb | 10002 | 904 |
| nexus_fastio | 8594 | 64 |
| nexus_tex | 8846 | 208 |
| nexus_net | 9906 | 528 |
| nexus_joy | 15038 | 180 |
| nexus_state | 9002 | 68 |
| nexus_compat | 6074 | 68 |
| nexus_dev | 6098 | 344 |
| nexus_audio3d | 9278 | 7452 |
| nexus_shaders | 11014 | 72 |
| nexus_saves | 9082 | 1500 |
| nexus_macro | 8478 | 1628 |
| **15 подплагинов** | **162118** | **15208** |

## Поддержать проект

Nexus Pro v4 полностью бесплатный и с открытым исходным кодом (MIT). Если плагин дал вторую жизнь твоей PSP и хочется поддержать дальнейшую разработку:

| Сеть | Адрес |
|---|---|
| **TON / USDT (TON)** | `UQCaBMEOYZBV28ikpWmXwGHeXW2KLERLzgbGOvlVyqvCbXVV` |
| **Bitcoin (BTC)** | `bc1qm2nw5uyma3uc6m38t2zc90wt6hryqg7tq568wg` |
| **Ethereum / EVM (ETH, USDT, USDC)** | `0x44b58f0C6B04C2561358A456e5B39c5b088A7773` |
