# Star Run на Android

Коснитесь золотой звезды или ведите пальцем по экрану. Корабль летит к указанной точке, счётчик увеличивается при сборе звезды. Сцена использует `Alpha::Engine::Runtime` и компоненты `Transform`. Android передаёт касания и предоставляет окно через NDK NativeActivity. Пример рисует пиксельный кадр 400 × 225 в буфер окна, обновляет симуляцию с шагом 1/60 секунды и останавливает таймер при паузе или потере окна.

Весь код приложения написан на C++. Минимальная версия CMake для примера — 3.28. Сборка проверена с CMake 4.5.2, Ninja, NDK r27c, Android SDK Platform 36, Build Tools 36.0.0 и JDK 17. Инструменты SDK и JDK требуются только при упаковке. Можно подключать установленный `Alpha::Engine` к собственной библиотеке отдельно от неё.

## Подготовка движка

Если у вас уже есть два установленных SDK AlphaEngine, перейдите к сборке приложения и укажите пути к своим каталогам `install`. Иначе выполните команды из корня репозитория. Укажите локальные пути к инструментам.

```sh
ndk=/path/to/ndk/27.2.12479018
android=/path/to/Android/Sdk
jdk=/path/to/jdk-17
out="$PWD/build/starrun"
arm32="$out/sdk-armv7"
arm64="$out/sdk-aarch64"

cmake --preset sdk-android-armv7-release -B "$out/engine-armv7" \
    -DCMAKE_ANDROID_NDK="$ndk" -DCMAKE_INSTALL_PREFIX="$arm32"
cmake --build "$out/engine-armv7" --target install
cmake --preset sdk-android-aarch64-release -B "$out/engine-aarch64" \
    -DCMAKE_ANDROID_NDK="$ndk" -DCMAKE_INSTALL_PREFIX="$arm64"
cmake --build "$out/engine-aarch64" --target install
```

## Сборка APK

Сначала соберите ARMv7. Второй проект собирает ARM64 и добавляет в APK библиотеку из первого проекта. Для отдельного ARM64 APK пропустите параметр `ALPHA_ANDROID_OTHER_LIBRARY` в новом каталоге сборки.

```sh
cmake -S "$arm32/examples/Android" -B "$out/armv7" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=armeabi-v7a \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DAlphaEngine_DIR="$arm32/lib/cmake/AlphaEngine" \
    -DALPHA_ANDROID_SDK="$android" -DALPHA_ANDROID_JAVA_HOME="$jdk" \
    -DALPHA_ANDROID_DEBUG_KEY="$out/debug.keystore"
cmake --build "$out/armv7"

cmake -S "$arm64/examples/Android" -B "$out/universal" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DAlphaEngine_DIR="$arm64/lib/cmake/AlphaEngine" \
    -DALPHA_ANDROID_SDK="$android" -DALPHA_ANDROID_JAVA_HOME="$jdk" \
    -DALPHA_ANDROID_DEBUG_KEY="$out/debug.keystore" \
    -DALPHA_ANDROID_OTHER_LIBRARY="$out/armv7/libStarRun.so"
cmake --build "$out/universal"
```

Готовый файл `$out/universal/StarRun-universal.apk` содержит обе ARM-архитектуры. Идентификатор приложения — `org.alphaengine.starrun`. По умолчанию пример использует отладочный ключ для локальной проверки.

Для собственной подписи добавьте при конфигурации приложения `-DALPHA_ANDROID_SIGNING=KEYSTORE`, `-DALPHA_ANDROID_KEYSTORE=/absolute/path/release.jks` и `-DALPHA_ANDROID_KEY_ALIAS=mygame`. Храните ключ за пределами каталога сборки и ресурсов. Передайте пароль хранилища через переменную окружения `ALPHA_ANDROID_STORE_PASSWORD`. Если у ключа отдельный пароль, укажите его в `ALPHA_ANDROID_KEY_PASSWORD`. Для обновления уже установленной игры используйте прежний ключ.

Сборка проверяет архитектуру ELF, экспорт `ANativeActivity_onCreate`, выравнивание сегментов на 16 КиБ, подпись APK, манифест и наличие каждой запрошенной ABI. Для повторной проверки готового пакета выполните

```sh
tools="$android/build-tools/36.0.0"
apk="$out/universal/StarRun-universal.apk"
"$tools/zipalign" -c -P 16 -v 4 "$apk"
"$jdk/bin/java" -jar "$tools/lib/apksigner.jar" verify --verbose "$apk"
"$tools/aapt2" dump badging "$apk"
```

По умолчанию с NDK r27c пример рассчитан на Android API 21 и выше. `ALPHA_ANDROID_MIN_API` и `ALPHA_ANDROID_TARGET_API` задают минимальный и целевой API приложения в манифесте. Параметры `ALPHA_ANDROID_COMPILE_API` и `ALPHA_ANDROID_BUILD_TOOLS` выбирают установленные версии платформы и инструментов SDK. Используйте одинаковый `ANDROID_PLATFORM` для обеих ABI и соответствующих SDK движка. Его уровень должен быть не выше минимального API из манифеста.

## Проверка без устройства

На Linux с установленным QEMU user mode добавьте `-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-arm` в первую команду настройки приложения и `-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-aarch64` во вторую. После сборки запустите

```sh
ctest --test-dir "$out/armv7" --output-on-failure
ctest --test-dir "$out/universal" --output-on-failure
```

Тест выполняет симуляцию, проверяет перевод координат касаний, обработку нулевого размера поверхности, сбор звёзд и запись пикселей с учётом шага строк. Жизненный цикл NativeActivity, показ кадра и реальные события ввода требуют устройства или системного образа Android.

## Упаковка собственного приложения

Создайте в отдельном проекте CMake цель с функцией `extern "C" void ANativeActivity_onCreate(ANativeActivity*, void*, std::size_t)` и внешней видимостью. Подключите помощник из установленного Android SDK движка.

```cmake
cmake_minimum_required(VERSION 3.28)
project(MyGame LANGUAGES CXX)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
find_package(AlphaEngine CONFIG REQUIRED COMPONENTS Engine)
include("${AlphaEngine_DIR}/android/AlphaAndroid.cmake")
add_library(MyGame SHARED MyActivity.cpp)
target_link_libraries(MyGame PRIVATE Alpha::Engine android log)
alpha_android_apk(TARGET MyGame PACKAGE org.example.mygame TITLE "My Game")
```

Цель `MyGame_apk` входит в обычную сборку. Используйте `c++_static` и линкуйте собственные зависимости статически. Упаковщик добавляет одну библиотеку приложения на ABI. Укажите при необходимости `OTHER_LIBRARY` для второй ABI, `ASSETS` для каталога игровых файлов, `RESOURCES` для каталога Android res, `ICON` для ссылки вида `@drawable/icon` и `MANIFEST` для своего шаблона манифеста с NativeActivity. В качестве образца шаблона подходит `lib/cmake/AlphaEngine/android/AndroidManifest.xml.in`.
