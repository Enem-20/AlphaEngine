# Свой модуль для AlphaEngine

`DriftPlugin` добавляет поведение `Example.Drift`. За секунду объект смещается на две единицы вправо. Аргумент `left` меняет направление. Модуль использует только публичные заголовки SDK. Проверочная программа запускает движок без окна и загружает собранную библиотеку по пути.

## Сборка отдельно от движка

Потребуются CMake 3.28 или новее, Ninja и установленный SDK для ПК с `ALPHA_DYNAMIC_MODULES=ON`. Возьмите комплект той же платформы, конфигурации и версии, с которым собираете игру. Для PS1 используется статическая сборка, поэтому этот пример предназначен для ПК.

Можно скопировать каталог `examples/Plugin` из SDK или `src/examples/Plugin` из репозитория. Чтобы сразу задать имя модуля и зафиксировать версию SDK, используйте генератор. В примере он создаёт новый каталог `MyPlugin` с одноимённой библиотекой и поведением `MyPlugin.Drift`. Готовые каталоги генератор не перезаписывает.

```sh
SDK=/path/to/sdk/install
cmake -DPROJECT_DIR=MyPlugin -P "$SDK/lib/cmake/AlphaEngine/CreatePlugin.cmake"
cd MyPlugin
```

Если имя каталога отличается от имени модуля, укажите `-DPLUGIN_NAME=MyPlugin` перед `-P`. В новом каталоге будет своя инструкция с выбранными именами. В скопированном вручную примере сохранены исходные имена. Из каталога модуля выполните следующие команды для локального Release SDK.

```sh
cmake -S . -B build -G Ninja -C "$SDK/lib/cmake/AlphaEngine/LocalSDK.cmake" -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

В PowerShell задайте `$SDK = "C:/path/to/sdk/install"` и используйте те же команды CMake. Файл `LocalSDK.cmake` выбирает компилятор установленного SDK. Для комплекта без этого файла передайте при конфигурации `-DAlphaEngine_DIR="$SDK/lib/cmake/AlphaEngine"` и укажите тот же набор инструментов, что у игры.

Тест `drift_plugin` создаёт два объекта, проверяет движение в противоположных направлениях, повторно загружает библиотеку и проверяет, что после выгрузки движение прекратилось. Чтобы собрать только модуль, добавьте при конфигурации `-DBUILD_TESTING=OFF`.

## Подключение к игре

Установите модуль в отдельную папку поставки игры. Параметр `--prefix` должен указывать на каталог, содержащий `bin`.

```sh
cmake --install build --prefix /path/to/game
```

В `bin/modules` появится `DriftPlugin.so` в Linux или `DriftPlugin.dll` в Windows. Загрузите файл в основном потоке между кадрами. Передайте функции ниже путь к файлу установленной библиотеки.

```cpp
#include <Alpha/Engine/Runtime.hpp>
using namespace Alpha::Engine;

Status addDrift(Runtime& game, GameObject& object, const char* path) {
    if (auto status = game.loadModule(path); !status) return status;
    if (auto status = object.addBehaviour("Example.Drift", "left"); !status)
        return fail(status.error());
    return {};
}
```

Достаточно вызвать `loadModule` один раз на модуль. Поведение можно подключать к любому числу объектов. При очередном `game.tick(dt)` движок вызовет `Drift::Update` для каждого из них. Полный пример обработки ошибок находится в `Check.cpp`.

## Адаптация шаблона

1. Замените `Drift` и код `Update` в `Drift.cpp`. Новые поведения добавьте в массив `behaviours` с уникальными именами. Храните состояние экземпляра в полях класса.
2. Замените `DriftPlugin` и `Example.Drift` в исходниках, проверке и CMake. Оставьте точку входа `alphaModule` и статическое время жизни дескрипторов. Функция `alpha_module` подключает SDK и настраивает экспорт, а `NO_API` отключает генерацию дополнительного API из заголовков.
3. Измените ожидаемые результаты в `Check.cpp`. Пересоберите, повторите тест и установите библиотеку в игру.
4. После замены файла повторно вызовите `game.loadModule(path)` или выгрузите модуль через `game.unloadModule("DriftPlugin")`. Для замены сохраните имя модуля. При ошибке ABI пересоберите библиотеку с SDK запущенной игры. Вручную значение `Module::abi` менять не требуется.

Для фиксации версии отдельного проекта плагина используйте `cmake -DPROJECT_DIR=. -P "$SDK/lib/cmake/AlphaEngine/UpdateSDK.cmake"`.
