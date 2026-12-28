# AlphaEngine

## Первая сборка

Для клонирования нужны Git и доступ в интернет. Поддерживаются хосты x86-64. Для сборки GCC из исходников выбирайте короткий путь без пробелов, например `C:\dev` на Windows. Эти команды относятся к ревизии с Toolchain Manager V2.

```sh
git clone https://github.com/Enem-20/AlphaEngine.git
cd AlphaEngine
```

Запустите одну команду для своей системы. Без аргументов скрипты выбирают `dev`.

| Система | Демо | Все реализованные платформы |
| --- | --- | --- |
| Ubuntu 24.04 | `./bootstrap.sh` | `./bootstrap.sh all` |
| Windows 11 | `.\bootstrap.cmd` | `.\bootstrap.cmd all` |
| С установленным CMake 3.28+ | `cmake --workflow --preset dev` | `cmake --workflow --preset all` |

При необходимости скрипт устанавливает CMake из APT на Ubuntu или распаковывает проверенный архив Kitware в `build/tools/windows` на Windows. До выбора workflow CMake генерирует `CMakePresets.json` из реестра платформ. Файл записывается только при изменениях. Для прямого запуска CMake и IDE в репозитории хранится готовый результат генерации.

Сам CMake инициализирует отсутствующие сабмодули. Уже открытые рабочие копии сохраняются. После смены ревизии можно явно синхронизировать их через `git submodule update --init --recursive`. Если в каталоге сборки остались настройки другого компилятора, используйте `cmake --workflow --fresh --preset dev`. Для групп обновляйте соответствующий дочерний пресет.

## Платформы и группы

Один и тот же аргумент подходит для обоих скриптов и `cmake --workflow --preset`. Список доступен через `cmake --workflow --list-presets`.

| Пресет | Что собирается |
| --- | --- |
| `linux`, `windows`, `ps1` | Платформа по отдельности |
| `linux-x86_64`, `windows-x86_64`, `ps1-mipsel` | Конкретная архитектура |
| `playstation` | Все реализованные PlayStation, сейчас PS1 |
| `xbox` | Семейство Xbox зарезервировано. Пока нет зарегистрированной цели, конфигурация завершается с диагностикой |
| `consoles` | Все реализованные консоли из `playstation` и `xbox` |
| `desktop` | Linux и Windows |
| `all` | Все зарегистрированные цели, сейчас Linux, Windows и PS1 |

Для каждой строки доступны префикс `sdk-` и суффиксы `-debug`, `-release`. Например, `./bootstrap.sh sdk-consoles-release` собирает Release SDK консолей. При отсутствии компилятора для зарегистрированной цели групповая сборка по умолчанию завершается ошибкой. Для частичной сборки можно явно задать `-DALPHA_GROUP_STRICT=OFF` при конфигурации.

## Другие сценарии

| Пресет для `cmake --workflow --preset` | Результат |
| --- | --- |
| `dev` | Движок и демо для текущей ОС в `build/dev/bin` |
| `check` | Отладочная сборка и тесты CTest |
| `ps1` | Диск `build/ps1/bin/AlphaPS1.cue` и `AlphaPS1.bin`, проверка образа |
| `sdk`, `sdk-release`, `sdk-ps1` | Установка SDK в `build/engine-<пресет>/install` |
| `game`, `game-release` | Игры на базе SDK для текущей ОС. При первом запуске недостающий SDK собирается автоматически |
| `project-all` | Автономный проект игры со всеми целями из реестра, Debug и Release SDK, инструментами и компиляторами обоих хостов |
| `project-<платформа или группа>` | Автономный проект с выбранными SDK для сборки на Windows и Linux |
| `project-<цели>-on-<хост>` | Проект для сборки только на указанном хосте, например `project-consoles-on-windows` |
| `project-<набор>` | Проект с SDK из списка `targets` в [ProjectSets.json](cmake/platforms/ProjectSets.json) |
| `refresh-presets` | Обновление пресетов после изменения платформ, групп или наборов SDK |
| `project-custom` | Разовый выбор SDK через `ALPHA_PROJECT_TARGETS` |
| `sdk-all-debug`, `sdk-all-release` | Комплекты Linux, Windows и PS1 в `build/sdk/<цель>/<конфигурация>` |

Ubuntu устанавливает недостающие системные пакеты через APT. Может понадобиться пароль для `sudo` или подтверждение Polkit. Параметр `-DALPHA_INSTALL_SYSTEM_DEPENDENCIES=OFF` запрещает установку и выводит список недостающих пакетов. На Windows CMake при необходимости размещает Ninja и MSYS2 в `build/tools/windows`. Для существующей установки MSYS2 можно задать `ALPHA_MSYS2_ROOT`.

Для PS1 также доступна [демка Waves](src/examples/WavesPS1/README.md) с переключением детализации и замером времени кадра. Она собирается в отдельном каталоге через `ALPHA_PS1_GAME`.

На настольных системах LuaJIT собирается из сабмодуля. Для шейдеров CMake получает Slang и собирает SPIRV-Cross и Shaderc. Сборка PS1 использует PSn00bSDK 0.24, MIPS GCC 16.2, freestanding libstdc++ и переносимую реализацию Lua. При сборке Linux из Windows используется отдельный sysroot Debian для x86-64.

## Инструменты сборки

Bootstrap, генерация пресетов, упаковка ресурсов и тесты движка обходятся без Python, Pillow и Node.js. Сторонние сабмодули могут содержать собственные скрипты. Общие модули сборки лежат в `cmake`. Файлы `CMakeLists.txt` модулей находятся рядом с исходниками.

- CMake генерирует пресеты до выбора workflow. Откройте корень репозитория в VS Code с расширением CMake Tools. После добавления платформы обновите пресеты командой из раздела ниже.
- [AlphaPack](src/tools/pack) собирается на хосте через GCC 16.2 с `-std=gnu++26 -freflection`. Кросс-сборке тоже нужен компилятор хоста. Для явного выбора есть `ALPHA_HOST_CXX_COMPILER`. В SDK входят исходники упаковщика. Формат архива APK2 и размер сектора 2048 байт сохранены.
- Рефлексия C++26 используется для описания материалов, привязок Lua и обнаружения C++-скриптов. Для автоматического обнаружения скриптов и привязок нужен компилятор с поддержкой рефлексии.
- Для [Shaderc](cmake/host-tools/recipes/Shaderc.cmake) в репозиторий включены таблицы зафиксированных версий glslang и SPIRV-Tools с лицензиями. При смене ревизий обновите таблицы в `shaderc-2025.1` и проверку версий в [ShaderTables.cmake](cmake/host-tools/recipes/ShaderTables.cmake).
- Отдельная утилита [AlphaBitmapFont](src/tools/font) создаёт BMFont и PNG. Ей нужны FreeType и libpng. Для обычной сборки игры эти библиотеки устанавливать отдельно не нужно.

```sh
cmake -S src/tools/font -B build/font -G Ninja -DCMAKE_CXX_COMPILER=/path/to/g++
cmake --build build/font
build/font/AlphaBitmapFont font.ttf assets/ui/font.fnt --size 36 --width 512
```

## Компиляторы и кеш

Менеджер выбирает пару хост и цель из [файла версий](cmake/toolchains/Toolchains.v2.lock.json). Он проверяет кеш, затем локальный архив и HTTPS-репозиторий. По умолчанию выбран [тег toolchains-v2-real192-v1](https://github.com/Enem-20/AlphaEngine/releases/tag/toolchains-v2-real192-v1). До публикации пакетов GitHub может отвечать 404. При недоступности архива сборка продолжается из сабмодулей. При несовпадении SHA-256 сборка останавливается.

Первичная сборка GCC из исходников может занять несколько часов и десятки гигабайт. Готовые архивы можно заранее положить в `build/packages/v2-lto/`. Исходная сборка сохраняется в `build/tools/`, распакованные V2-компиляторы по умолчанию находятся в `~/.cache/alphaengine/toolchains` либо `%LOCALAPPDATA%\AlphaEngine\toolchains`.

Переменные `ALPHA_TOOLCHAIN_V2_URL`, `ALPHA_TOOLCHAIN_V2_PACKAGES` и `ALPHA_TOOLCHAIN_V2_CACHE` можно задать через окружение перед первой конфигурацией либо через `-D`. Для переопределения настроек разделите конфигурацию и сборку.

```sh
cmake --preset dev -DALPHA_TOOLCHAIN_V2_PACKAGES=/path/to/packages -DALPHA_TOOLCHAIN_V2_OFFLINE=ON
cmake --build --preset dev
```

Флаг `ALPHA_TOOLCHAIN_V2_OFFLINE` отключает сетевой поиск архивов компиляторов. Для остальных зависимостей по-прежнему может понадобиться сеть. Флаг `ALPHA_TOOLCHAIN_ALLOW_SOURCE=OFF` запрещает сборку отсутствующего компилятора из исходников. Для проверки исходной сборки используется `ALPHA_USE_PREBUILT_TOOLCHAINS=OFF`. Параллелизм регулируют `ALPHA_GCC_BUILD_JOBS`, `ALPHA_PS1_GCC_JOBS` и `ALPHA_SHADER_TOOLS_JOBS`.

## Игра без репозитория движка

### Создание из клона

Из корня AlphaEngine запустите одну команду с CMake 3.28+.

```sh
cmake --workflow --preset project-all
```

Пресет создаёт `build/projects/MyGame`. Он инициализирует сабмодули, проверяет архивы, собирает SDK Debug и Release для каждой цели группы `all` и добавляет инструменты для Linux и Windows x86-64. Сейчас доступны Linux, Windows и PS1. Для другого имени или расположения задайте переменную окружения `ALPHA_PROJECT_DIR` до запуска. Имя каталога определяет имя игры. Существующий каталог генератор не перезаписывает.

В VS Code выберите workflow `project-all` (Create an offline game for every registered target) и нажмите **Run Workflow**. Дождитесь сообщения `Created …/build/projects/MyGame` в выводе CMake. Каталоги `build/groups` и `build/project-all` содержат промежуточные файлы. Откройте папку игры как отдельную рабочую область и выберите в ней workflow `all`.

### Выбор SDK и компьютера разработчика

В списке **Run Workflow** префикс `project-` означает создание игры. После него указывается целевая платформа, архитектура или группа. Суффикс `-on-…` задаёт, на какой системе разработчик будет собирать игру. По умолчанию включены оба хоста. Создать комплект для Windows можно и на Linux.

| Пресет | Цели игры | Где можно собирать игру |
| --- | --- | --- |
| `project-ps1`, `project-ps1-mipsel` | PS1 | Windows и Linux |
| `project-windows-on-linux` | Windows | Linux |
| `project-desktop` | Windows и Linux | Windows и Linux |
| `project-windows-ps1-on-windows` | Windows и PS1 | Windows |
| `project-linux-ps1` | Linux и PS1 | Windows и Linux |
| `project-playstation-on-windows` | Все реализованные PlayStation, сейчас PS1 | Windows |
| `project-consoles-on-linux` | Все реализованные консоли, сейчас PS1 | Linux |
| `project-all-on-windows` | Windows, Linux и PS1 | Windows |

В VS Code выберите workflow `project-windows-ps1-on-windows` и нажмите **Run Workflow**. Папка игры появится в `build/projects/windows-ps1-on-windows/MyGame`. Откройте её отдельно и запустите `all`, чтобы собрать Windows и PS1.

### Свой workflow со списком targets

1. Добавьте именованный набор в [cmake/platforms/ProjectSets.json](cmake/platforms/ProjectSets.json). В массиве `targets` можно сочетать платформы, группы и конкретные архитектуры. Ниже показано содержимое файла с дополнительным набором `studio`.

   ```json
   {
     "windows-ps1": { "targets": ["windows", "ps1"] },
     "linux-ps1": { "targets": ["linux", "ps1"] },
     "studio": { "targets": ["windows-x86_64", "playstation"] }
   }
   ```

2. Сохраните файл и запустите **Run Workflow → refresh-presets**. Генератор проверит названия и обновит `CMakePresets.json`. При ошибке сохранится предыдущая версия пресетов.
3. Выберите `project-studio` для обоих хостов, `project-studio-on-windows` или `project-studio-on-linux` для одного. Имя набора определяет папку проекта. Для другого имени игры или каталога доступна переменная `ALPHA_PROJECT_DIR`.

После сохранения файла оба workflow можно запустить и из терминала.

```sh
cmake --workflow --preset refresh-presets
cmake --workflow --preset project-studio-on-windows
```

Для разового выбора без изменения файла доступен `project-custom`. Одна и та же команда работает в PowerShell, cmd и Bash.

```sh
cmake -E env ALPHA_PROJECT_TARGETS=windows,ps1 ALPHA_PROJECT_HOSTS=windows ALPHA_PROJECT_DIR=build/projects/Glider cmake --workflow --preset project-custom
```

В `ALPHA_PROJECT_TARGETS` можно сочетать платформы, архитектуры и группы, например `linux-x86_64,consoles`. Повторы удаляются. Пустая группа, например `xbox` до добавления первой платформы, или опечатка останавливает генерацию до загрузки пакетов. Для `ALPHA_PROJECT_HOSTS` доступны `linux`, `windows` и `all`. После переноса игры её workflow `all` собирает только выбранные цели.

Генератор собирает Debug и Release SDK выбранных целей. Для каждого хоста он также включает родной GCC 16.2 для сборки упаковщика ресурсов `AlphaPack`. Например, комплект PS1 для Windows содержит MIPS GCC и Windows GCC. SDK игры для Windows в него не входит. Во время генерации могут понадобиться дополнительные компиляторы и инструменты для текущего компьютера.

### Получение пакетов

Если HTTPS-сервер не отдаёт архив, `project-all` собирает недостающие пакеты из закреплённых исходников. Поддерживаются все шесть комбинаций хоста и цели для [GCC 16.2.0](cmake/toolchains/Toolchains.v2.lock.json) и [инструменты обоих хостов](cmake/host-tools/Portable.lock.json). Для первой сборки нужен интернет. Готовые архивы можно брать из `ALPHA_TOOLCHAIN_V2_PACKAGES` или по HTTPS из `ALPHA_TOOLCHAIN_V2_URL`.

Сборка полного комплекта из исходников выполняется в Linux x86-64. Нужны CMake 3.28+, Git, Ninja, средства сборки GNU, заголовки libarchive и Wine для проверки Windows-компиляторов. В Ubuntu установка системных зависимостей может запросить права администратора. Windows CMake под Wine автоматически вызывает Linux-сборщик. На обычной Windows для этого пути нужен установленный дистрибутив WSL с CMake 3.28+ и Git. Если все архивы доступны, WSL не требуется.

Первая компиляция GCC может занять несколько часов. Журналы и промежуточные файлы сохраняются в `build/project-all/source`. В WSL сборка идёт в файловой системе Linux в `~/.cache/alphaengine/source`. При обрыве повторите ту же команду. Готовые этапы будут использованы повторно. Архивы, собранные локально, и их отдельный `Toolchains.v2.lock.json` остаются в `build/project-all/inputs`. Системные требования к glibc этих архивов зависят от компьютера, на котором они собраны. Исходный файл версий релиза сохраняется.

Для каждого архива `project-all` сначала проверяет настроенный каталог пакетов (по умолчанию `build/packages/v2-lto`), затем `packages` внутри `ALPHA_TOOLCHAIN_V2_CACHE` и только потом HTTPS-репозиторий. Если файл найден, но контрольная сумма архива GCC или инструментов неверна, генерация останавливается. Для генерации без сети нужны также локальные сабмодули, системные зависимости и PSn00bSDK. Подходит архив `PSn00bSDK-0.24-Linux.zip` или `PSn00bSDK-0.24-win32.zip` рядом с остальными пакетами либо установка, заданная через `ALPHA_PS1_SDK`.

Промежуточные сборки SDK находятся в `build/project-all`. Если проект для Linux должен собираться и на Windows, используется sysroot компилятора Windows → Linux. При создании на Linux проекта только для Linux-хоста используются местные системные библиотеки и отдельный каталог `build/project-all/native-linux`. Обычные пресеты `sdk-all-debug` и `sdk-all-release` сохраняют свои каталоги сборки.

### Сборка готовой игры

Из каталога игры запустите сборку для всех платформ или для одной из них.

```sh
cmake --workflow --preset all
cmake --workflow --preset all-debug
cmake --workflow --preset ps1
```

Для переноса скопируйте всю папку игры вместе с `external/preloaded`, сохранив относительные символические ссылки и права на исполнение. Можно исключить каталог `build`. Для сборки нужны CMake 3.28+ и Ninja. Список пресетов выводит `cmake --workflow --list-presets`. Сеть, репозиторий AlphaEngine и его сабмодули не требуются.

Если Linux-версия игры собрана в Windows или через Wine, после переноса проверьте право на запуск. Для игры с именем `MyGame` его можно установить командой `chmod u+x build/linux/bin/MyGame`.

### Создание из готового SDK

Для создания нового проекта нужен комплект SDK. В примере `/sdk` — установленный настольный SDK с генератором, `/data` — каталог подготовленных пакетов. Укажите свои пути и новое имя папки игры.

```sh
cmake -DALPHA_PORTABLE_CONFIGURED_SDKS=ON \
      -DALPHA_CONFIGURED_SDK_ROOT=/data \
      -DALPHA_PROJECT_EMBED_ARCHIVES=ON \
      -DALPHA_PROJECT_DIR=/work/MyGame \
      -P /sdk/lib/cmake/AlphaEngine/scripts/CreateProject.cmake
cd /work/MyGame
cmake --workflow --preset all
```

Из исходного дерева можно вызвать тот же [генератор](cmake/scripts/CreateProject.cmake) через `-P cmake/scripts/CreateProject.cmake` и указать `-DALPHA_CONFIGURED_SDK_ROOT="$PWD/build"`, если в `build` уже есть все входные пакеты.

Для частичного комплекта перед `-P` добавьте, например, `-DALPHA_PROJECT_TARGETS=windows,ps1 -DALPHA_PROJECT_HOSTS=windows`.

- Для каждой цели нужны Debug и Release SDK в `sdk/<цель>/<конфигурация>` или `<конфигурация>-sdk-independent/<цель>/install`. Конфигурации называются `debug` и `release`.
- Инструменты хостов с манифестами лежат в `release-host-tools/<хост>`, архивы GCC 16.2 и `Toolchains.v2.lock.json` — в `packages/v2-lto`. Для PS1 также нужен `tools/ps1/PSn00bSDK-0.24-Linux` или вариант `-win32` на Windows.

С `ALPHA_PROJECT_EMBED_ARCHIVES=ON` генератор проверяет и копирует архивы в проект для автономной сборки. Без этого флага менеджер ищет компиляторы в кеше, в `ALPHA_TOOLCHAIN_V2_PACKAGES` и по HTTPS. До публикации архивов для чистой машины используйте локальные пакеты.

## Контракт игрового Runtime

Вызывайте `tick()`, `shutdown()` и операции со сценой из потока, создавшего игру. Сохраняйте и загружайте игру, регистрируйте компоненты и меняйте модули между кадрами. Это ограничение действует и в `afterUpdate`. Для `saveGameAsync()` движок сначала получает снимок на потоке владельца и только затем передаёт запись в очередь задач.

Обе реализации Runtime проверяют входной кадр до симуляции. Если переданы некорректные буферы, отсутствует трансформация объекта или указано неизвестное окно, очередь рисования сохраняется. Вызовы `tick()` и `shutdown()` во время загрузки или выгрузки модуля отклоняются до изменения сцены и очередей. Если ошибка возникла уже в игровом обработчике, движок очищает команды кадра. Повторный вызов `tick()` в этом случае может снова выполнить игровую логику.

`shutdown()` ждёт завершения задач до остановки сцены. Повторный вызов безопасен. После остановки `shouldQuit()` возвращает `true`, а `tick()`, `graphicsInfo()`, `capabilities()` и `hasModule()` возвращают ошибку. Ранее полученные `resources()` и `audio()` также отклоняют добавление ресурсов и загрузку звуков. На десктопах закрытая очередь отклоняет новые задачи. Для задач с результатом `Status` или `Result<T>` возвращается готовый результат с ошибкой, для остальных проверяйте `future.valid()` перед `get()`. На PS1 задачи выполняются синхронно.

Графический модуль сообщает о поддержке нескольких окон, программируемых шейдеров и обработки геометрии через `PresentationFeatures`. Флаги независимы. Пример регистрации таблицы сервисов есть в [RendererModule.cpp](src/modules/renderer/RendererModule.cpp).

## Добавление платформы или группы

1. В `cmake/platforms/<имя>/Platform.cmake` зарегистрируйте платформу и её конкретные архитектуры через `alpha_register_platform` и `alpha_register_target`. Укажите прямое членство в `GROUPS`. Для стандартных пресетов укажите в `PRESET` имя платформы в нижнем регистре. Файл `Presets.json` рядом с описанием платформы позволяет переопределить настройки. Для собственной процедуры сборки добавьте `Build.cmake` по примеру PS1.
2. Настройте выбор инструментов в `cmake/toolchains/resolvers/<имя>/Resolver.cmake`. Для каждой цели нужен зарегистрированный обработчик. В состав групп попадают только конкретные цели.
3. Простые группы появляются из `GROUPS` автоматически. Вложенность задаётся в [Groups.cmake](cmake/platforms/Groups.cmake). Например, `alpha_register_group(NAME handheld GROUPS consoles)` включает все цели семейства `handheld` в `consoles`. В `all` каждая цель попадает ровно один раз.
4. Запустите `./bootstrap.sh <группа>` или `.\bootstrap.cmd <группа>`. Для генерации без сборки используйте `cmake -P cmake/scripts/superbuild/PreparePresets.cmake`. Актуальность файла проверяет `cmake -DALPHA_CHECK_PRESETS=ON -P cmake/scripts/superbuild/PreparePresets.cmake`.

Общие настройки хранятся в `CMakePresets.base.json`. Личные настройки размещайте в `CMakeUserPresets.json`. Сгенерированный `CMakePresets.json` включайте в изменения вместе с описанием платформы.

В [тестовом реестре](tests/platform_registry/Mobile/Platform.cmake) есть примеры для macOS, Android и iOS, в том числе для разных архитектур и пересекающихся групп. Для включения этих платформ в обычный `all` нужны соответствующие SDK, компиляторы и реализации платформенного API.

### Поддержка автономных проектов

Для `project-*` добавьте рядом с `Platform.cmake` файл `Project.cmake`. [Диспетчер](cmake/platforms/ProjectRules.cmake) находит макросы по имени `alpha_<платформа>_project_<операция>(id)` в нижнем регистре. Параметр `id` содержит полное имя цели с архитектурой. В [тестовом примере](tests/platform_registry/Fixture/Project.cmake) один файл обслуживает две архитектуры.

В начале `Project.cmake` укажите, какие цели поддерживают эти правила, каким компилятором и на каких хостах их можно собирать. Например, для Linux используется такая запись.

```cmake
include_guard(GLOBAL)
alpha_project_support(PROVIDER GCC TARGETS linux-x86_64 HOSTS linux-x86_64 windows-x86_64)
```

В `TARGETS` можно перечислить несколько идентификаторов. Добавляйте архитектуру в список после подготовки её рецептов. Пока цель отсутствует в списке для выбранного компилятора, генератор отклонит её до скачивания пакетов.

| Операции | Назначение |
|---|---|
| `toolchain` | Обязательная настройка компилятора в автономной игре, включая вложенные проверки CMake |
| `compiler`, `prepare_source`, `build_sdk` | Сборка отсутствующего компилятора из исходников, подготовка исходников и дополнительного SDK |
| `canadian`, `windows_archive` | Дополнительные настройки кросс-компилятора для Windows и подготовка его архива |
| `inputs`, `package_input`, `sdk_args` | Выбор зависимостей, извлечение данных из пакета и аргументы сборки SDK |
| `check`, `validate_sdk`, `copy_sdk`, `stage` | Проверка зависимостей и содержимого SDK, копирование платформенных файлов в проект |
| `preset`, `debugger` | Настройки пресета, цели сборки, тесты и запуск из VS Code |

Реализуйте только нужные операции. Для сборки компилятора из исходников требуется `compiler`. Для новых пар хоста и цели добавьте проверенные записи GCC 16.2.0 в [Toolchains.v2.lock.json](cmake/toolchains/Toolchains.v2.lock.json). До загрузки архивов генератор проверяет правила, обработчики выбора инструментов и записи для всех выбранных пар. См. примеры для [Linux](cmake/platforms/Linux/Project.cmake), [Windows](cmake/platforms/Windows/Project.cmake) и [PS1](cmake/platforms/PS1/Project.cmake).
