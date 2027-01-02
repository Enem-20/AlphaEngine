# AlphaEngine в обычном приложении C++

Пример для установленного SDK Linux, Windows или Android. Приложение само определяет функцию `main`, создаёт мир без окна и выполняет 32 шага симуляции. Тест проверяет итоговое положение объекта.

В существующем проекте CMake подключите библиотеку к вашей цели.

```cmake
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)
target_link_libraries(MyApp PRIVATE Alpha::Engine)
```

Для этого варианта нужны заголовки, библиотеки и файлы конфигурации настольного SDK. CMake использует требования цели к стандарту C++, отражению и обработке исключений. Профиль оптимизации остаётся под управлением приложения. Поиск AlphaTool, сборка игровых ресурсов и регистрация игровых систем пропускаются. Для игры с `alpha_add_game` сохраните стандартный вызов `find_package(AlphaEngine CONFIG REQUIRED)`. Проекты PS1 используют прежний пресет и SDK для консоли.

## Проверка

Из корня движка с установленным локальным SDK выполните команды

```sh
sdk="$PWD/build/workflows/editor-release/install"
cmake -S src/examples/Library -B build/library -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -C "$sdk/lib/cmake/AlphaEngine/LocalSDK.cmake"
cmake --build build/library
ctest --test-dir build/library --output-on-failure
```

Файл `LocalSDK.cmake` задаёт пути к пакету и компилятору на машине сборки. При использовании переносимого SDK укажите `-DCMAKE_PREFIX_PATH="$sdk"` и выберите совместимый компилятор через `-DCMAKE_CXX_COMPILER`. При запуске вне CTest в Windows добавьте каталог `bin` установленного SDK в `PATH` текущего процесса.

## Репликация компонентов

Пример [replication.cpp](replication.cpp) встраивает `Net::SceneReplication` в приложение со своим `main`. Два плана имитируют сервер и клиент внутри одного Runtime. К корню 42 добавлен дочерний объект `Shield` с ID 43 через `plan.add(**shield, 0, components, 42)`. Сервер создаёт группу через `spawn`, передаёт позицию и `Health.hp` и удаляет группу через `despawn`. Клиент получает щит через `plan.find(runtime, id, 43)`. Поле `Health.local` остаётся локальным. Для автоматического выбора полей используется статическая рефлексия C++26. В C++23 задайте список через `networkFields`.

При использовании UDP передайте схему и размер в `Net::SceneSession::open`, а в `tick` передайте функции захвата и приёма снимка. Для [защищённой сессии](../Multiplayer/README.md#защищённая-сессия) нужны libsodium и отдельный ключ на игрока. Для собственного сервера с `Net::Server` и `Net::Client` подключайте `Net::SecureDatagram`, как в [AlphaServer](../Multiplayer/Server.cpp).

Для предсказания зарегистрируйте объекты через `prediction.add(object, sourceId, parentTemplateId)` у `Net::ScenePrediction`. Для корня передайте 0 последним аргументом. Свою симуляцию задайте через `prediction.simulator(version, step)` до открытия сессии. Передайте `prediction.schema(plan.schema(), settings.tickRate)` при открытии и вызывайте `session.tick(runtime, capture, receive, prediction)` на обеих сторонах. При изменении состава реплик вызывайте `prediction.sync(plan)`. В обработчике снимка сделайте это сразу после успешного `plan.receive`, до повторения неподтверждённых команд. Проверяйте результат каждой операции.

```sh
cmake -S src/examples/Library -B build/library -DALPHA_LIBRARY_REPLICATION=ON
cmake --build build/library --target ReplicateFields --config Release
ctest --test-dir build/library -C Release -R replicated_fields --output-on-failure
```

## Snowfall

Дополнительный пример использует только `Alpha::Engine`. На старте программа создаёт 4096 снежинок и запускает 96 шагов симуляции. Падающие снежинки имеют координаты и скорость. Планировщик Jobs обновляет координаты пакетами. После завершения задач снежинки на крышах переходят в архетип с одними координатами. Программа сверяет положение каждой снежинки с расчётным, выводит текстовый кадр и завершается. Точка обозначает летящую снежинку, звёздочка обозначает осевший снег.

В каталоге сборки из предыдущего раздела включите дополнительную цель.

```sh
cmake -S src/examples/Library -B build/library -DALPHA_LIBRARY_SNOWFALL=ON
cmake --build build/library --target Snowfall --config Release
ctest --test-dir build/library -C Release -R snowfall -V
```

Ожидаемый итог после 96 шагов — 3743 падающих и 353 осевших снежинки. Для возврата к сборке одного Host используйте `-DALPHA_LIBRARY_SNOWFALL=OFF`.

## Android

Сборка проверена в Linux с NDK r27c и API 21. Укажите каталог NDK в `ANDROID_NDK_ROOT`. Для 32-битной цели замените значения трёх переменных по таблице. Каждая архитектура использует отдельные каталоги установки и сборки.

| Цель | `arch` | `abi` | `emulator` для проверки на Linux |
| --- | --- | --- | --- |
| ARM64 | `aarch64` | `arm64-v8a` | `qemu-aarch64` |
| ARM32 | `armv7` | `armeabi-v7a` | `qemu-arm` |

Из корня движка установите Embedded SDK и соберите оба клиента из поставки.

```sh
arch=aarch64
abi=arm64-v8a
emulator=qemu-aarch64
ndk="$ANDROID_NDK_ROOT"
root="$PWD/build/android/$arch"
sdk="$root/install"
cmake --preset "sdk-android-$arch-release" -B "$root/sdk" \
    -DCMAKE_ANDROID_NDK="$ndk" -DCMAKE_INSTALL_PREFIX="$sdk" \
    -DALPHA_INSTALL_SYSTEM_DEPENDENCIES=OFF
cmake --build "$root/sdk" --target install
cmake -S "$sdk/examples/Library" -B "$root/clients" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DCMAKE_BUILD_TYPE=Release \
    -DAlphaEngine_DIR="$sdk/lib/cmake/AlphaEngine" -DALPHA_LIBRARY_SNOWFALL=ON
cmake --build "$root/clients"
```

Результат — два исполняемых файла для системного загрузчика Android. Для приложения с окном и сенсорным вводом откройте [отдельный пример сборки APK](../Android/README.md). При использовании NDK r27c в собственном проекте без модулей C++ установите `CMAKE_CXX_SCAN_FOR_MODULES` в `OFF` перед созданием цели, как в [примере](CMakeLists.txt).

Для дополнительной проверки под Linux нужен QEMU в режиме эмуляции процессов. [Тестовый проект](../../../tests/android/CMakeLists.txt) статически линкует Bionic для запуска без системного загрузчика Android. Он проверяет Host, Snowfall, задачи, потоки, числа JSON, шейдерные выражения, ввод и вывод, ECS и Runtime.

```sh
cmake -S tests/android -B "$root/check" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DCMAKE_BUILD_TYPE=Release \
    -DAlphaEngine_DIR="$sdk/lib/cmake/AlphaEngine" \
    -DCMAKE_CROSSCOMPILING_EMULATOR="$emulator"
cmake --build "$root/check"
ctest --test-dir "$root/check" --output-on-failure --timeout 60
```
