# Macro — Modern Console & Text Editor (Vulkan + GLFW)

## Обзор проекта
`macro` — десктопное приложение на C++20 с GPU-рендерингом через **Vulkan 1.3**, **GLFW 3.4**, **GLM** и **stb_truetype**, объединяющее современный терминал и текстовый редактор в едином окне.

## История и структура изменений

### 1. Базовая настройка проекта и шрифтов
- Настроен [macro.vcxproj](macro.vcxproj) (`Debug|x64`, `Release|x64`, `stdcpp20`, `C:\VulkanSDK\1.4.304.0\Include`, `C:\Users\Asan\source\repos\commonLib`, `glfw-3.4.bin.WIN64\lib-vc2022`, `glfw3.lib`, `vulkan-1.lib`).
- Загружены моноширинные шрифты в `fonts/`: `JetBrainsMono-Regular.ttf`, `JetBrainsMono-Bold.ttf`, `JetBrainsMono-Italic.ttf`, `FiraCode-Variable.ttf`, `IBMPlexMono-Regular.ttf`.
- Подключён `stb_truetype.h` для растеризации глифов.

### 2. Рендерер и шрифтовой атлас
- [FontAtlas.hpp](FontAtlas.hpp): запекает `JetBrainsMono-Regular.ttf` в атлас `1024x1024` (`R8_UNORM`) с поддержкой ASCII (`0x0020..0x007E`), кириллицы (`0x0400..0x04FF`), базовой пунктуации (`0x2013..0x2026`) и псевдографики (`0x2500..0x257F`), а также резервирует белый `4x4` тексель для заливки прямоугольников. Содержит хелперы `hexColor` и `TextEncoding` (`utf8ToUtf32`, `utf32ToUtf8`, `pathToUtf8`, `utf8ToPath`).
- [VulkanUIEngine.hpp](VulkanUIEngine.hpp) + [shaders/ui.vert](shaders/ui.vert) + [shaders/ui.frag](shaders/ui.frag) + [UIShaders_spv.hpp](UIShaders_spv.hpp): 2D-рендерер на Vulkan (`VK_FORMAT_B8G8R8A8_UNORM`, alpha-blending, динамический vertex buffer, батчи с `vkCmdSetScissor`, обработка ресайза окна).

### 3. Консольный блок ввода текста
- [UIConsoleTextBox.hpp](UIConsoleTextBox.hpp):
  - Фон `#2E0922`, базовый цвет текста `#FFFFFF`, посимвольное хранение цвета (`ColoredChar`).
  - Мигающая блочная каретка (как в терминале) с инвертированием цвета символа под ней.
  - Установка каретки кликом мыши, выделение перетаскиванием, прокрутка колесом мыши.
  - Горячие клавиши: `Ctrl+C`, `Ctrl+V`, `Ctrl+X`, `Ctrl+A`, `Shift + стрелки/Home/End`, `Ctrl + Left/Right`, `Tab`, `Backspace`, `Delete`.
  - В консольном режиме (`setConsoleMode(true)`): защита истории вывода и приглашения с путём (`protectedPos_`), история команд (`Up` / `Down`).

### 4. Терминал и встроенный редактор файлов
- [TerminalSession.hpp](TerminalSession.hpp):
  - Асинхронный запуск команд через `cmd.exe /c <cmd>` с `CreateProcessW` и чтением `stdout`/`stderr` в отдельном потоке.
  - Автоматическая нормализация кодировки (`normalizeToUtf8`): валидный UTF-8 сохраняется как есть, а вывод Windows OEM (CP866) корректно декодируется в UTF-8 без искажений русских символов.
  - `AnsiParser`: разбор ANSI SGR-последовательностей (`\x1b[...m`: 16 цветов, 256-палитра, 24-bit RGB) с очисткой прочих escape-кодов.
  - Встроенные команды: `cd`, `cls` / `clear`, `exit`, `macro <путь к файлу>`.
  - В режиме редактора файла: `Ctrl+S` — сохранение, `Ctrl+X` — выход из файла.

### 5. Боковая панель, проводник директории, ASCII-логотип и динамическая компоновка
- [main.cpp](main.cpp) и [UIFileExplorer.hpp](UIFileExplorer.hpp):
  - При старте в центральной области отображается одноцветный ASCII-логотип `MACRO` тёмно-жёлтого цвета (`#C89B2B`) на фоне `#2E0922`.
  - Слева расположена боковая панель шириной `50px` на всю высоту окна с двумя ASCII-кнопками:
    1. Сверху (`[/]`): переключение панели **исследования директории** (ширина `250px`).
    2. Снизу (`>_`): переключение панели **терминала** (высота `300px`).
  - **Панель файлов ([UIFileExplorer.hpp](UIFileExplorer.hpp))**: отображает дерево файлов и папок текущей директории с иерархией через `|` и `-`, индикатором раскрытия (`>` / `v`) справа от папок, сворачиванием/разворачиванием папок и открытием файлов по клику.
  - **Динамический пересчёт размеров панелей (`firstPanel`)**:
    - Если первой открыта панель файлов, терминал открывается только на свободную ширину справа (`x = 50 + explorerWidth`). При закрытии панели файлов терминал расширяется до `x = 50`.
    - Если первым открыт терминал, панель файлов открывается только на свободную высоту над терминалом (`height - terminalHeight`). При закрытии терминала панель файлов разворачивается на всю высоту.
    - Центральная рабочая область (ASCII-логотип или открытый редактор файла) всегда занимает оставшееся свободное пространство.

### 6. Выравнивание границ, ресайз панелей, выделение файла и подсветка в терминале
- **Единое выравнивание и чёткие границы (`1px`)**:
  - Убраны внутренние отступы у редактора и его статус-бара: теперь левая и правая границы окна редактора, статус-бара, терминала и проводника идеально выровнены вплотную друг к другу.
  - Толщина всех рамок и разделителей зафиксирована в `1.0f` px с округлением координат до целых пикселей (`std::round`), чтобы все линии имели одинаковую толщину без субпиксельных артефактов.
- **Интерактивное изменение размера панелей мышью ([main.cpp](main.cpp))**:
  - Правый край панели файлов (`explorerWidth`, от `160px`) тянется по горизонтали (`GLFW_HRESIZE_CURSOR`).
  - Верхний край терминала (`terminalHeight`, от `120px`) тянется по вертикали (`GLFW_VRESIZE_CURSOR`).
  - Левая боковая панель с кнопками (`50px`) имеет фиксированную ширину и не изменяется.
- **Постоянное выделение открытого файла ([UIFileExplorer.hpp](UIFileExplorer.hpp))**:
  - Выбранный/открытый файл подсвечивается в дереве (`selectedPath_`) с левой акцентной полосой `#FF79C6` до закрытия файла (`Ctrl+X`).
- **Подсветка синтаксиса ввода и вывода команд ([UIConsoleTextBox.hpp](UIConsoleTextBox.hpp), [TerminalSession.hpp](TerminalSession.hpp))**:
  - Живая подсветка вводимой команды (`rehighlightConsoleInput`): имя команды (`#50FA7B`), флаги `-`/`/` (`#FFB86C`), строки в кавычках (`#F1FA8C`), операторы `|`, `&`, `>`, `<`, `;` (`#FF79C6`), переменные `$VAR`/`%VAR%` (`#BD93F9`), аргументы (`#FFFFFF`).
  - Умная расцветка вывода популярных команд (`dir`, `ping`, `ipconfig`, `systeminfo`, `tree`) и системных ошибок (`#FF5555`), если утилита не выдала собственные ANSI-цвета.

### 7. Горизонтальный скроллинг редактора, модульная подсветка C++ и контекстное автозаполнение
- **Ограничение горизонтального скроллинга и `Ctrl + Колесо мыши` ([UIConsoleTextBox.hpp](UIConsoleTextBox.hpp))**:
  - Горизонтальная прокрутка (`scrollX_`) теперь ограничена реальной шириной самой длинной строки (`computeMaxScrollX`), бесконечный скроллинг вправо/влево убран.
  - При зажатом `Ctrl` вертикальное колесо мыши прокручивает текст по горизонтали.
- **Модульная система поддержки языков ([ILanguageSupport.hpp](ILanguageSupport.hpp))**:
  - Выделен интерфейс `ILanguageSupport` и реестр `LanguageRegistry`, позволяющие подключать отдельные модули подсветки и автозаполнения по расширению файла.
  - В редакторе подсветка работает с **debounce** (`180 мс` после остановки ввода через `update(now)` + переиспользование буферов `scratchLines_`/`scratchColors_`), чтобы не перегружать CPU при быстром наборе в больших файлах.
- **Поддержка C/C++ ([CppLanguageSupport.hpp](CppLanguageSupport.hpp))**:
  - Подсветка ключевых слов, встроенных и `std::` типов, чисел (включая `0x`/`0b`/`1'000`), строк, raw-строк `R"delim(...)delim"`, комментариев (`//` и многострочных `/* ... */`), директив препроцессора, вызовов функций, макросов и обращений к полям (`.member` / `->member`).
  - **Кеширование символов из `#include`**: сканирует подключаемые заголовки (`.h`, `.hpp` и др.) с кешем по `(путь, время модификации)` и подписью списка `#include`, подсвечивая пользовательские классы, структуры, функции и макросы.
  - **Контекстное автозаполнение парных символов**:
    - `()`, `[]`, `{}` — автозакрытие с пропуском при вводе внутри комментариев/строк или перед идентификатором; overtype при вводе закрывающей скобки.
    - `""`, `''` — автозакрытие вне строк/комментариев/экранирования и без срабатывания на разделитель разрядов `1'000`.
    - `<>` — автозакрытие только в подходящем контексте (`#include <`, `template<`, `*_cast<`, шаблонные/STL-имена и `PascalCase<`), но не в сравнениях (`a < 4`) или `<<`.
    - `Backspace` между пустой парой удаляет оба символа.

### 8. Модульная поддержка Python, HTML, CSS и JavaScript / Node.js
- **Общие утилиты (`LangUtils` в [ILanguageSupport.hpp](ILanguageSupport.hpp))**: вынесены общие хелперы (`fillRange`, `toAscii`, `toLowerAscii`, `isEmptyPair`, `replaceNextChar`).
- **Python ([PythonLanguageSupport.hpp](PythonLanguageSupport.hpp))**: `.py`, `.pyw`, `.pyi` — подсветка ключевых слов, встроенных типов/функций, декораторов `@...`, f-строк (`f"..."` с `{...}`), тройных строк `"""..."""` / `'''...'''`, комментариев `#`, кеширование локальных импортов `import` / `from ... import`, автозакрытие скобок, кавычек и `{}` внутри f-строк.
- **JavaScript / Node.js ([JsLanguageSupport.hpp](JsLanguageSupport.hpp))**: `.js`, `.mjs`, `.cjs`, `.jsx`, `.ts`, `.tsx` — подсветка ключевых слов, Node.js глобалов и модулей (`process`, `Buffer`, `require`, `fs`, `path`, `http`, `crypto` и др.), шаблонных строк `` `...` `` с `${...}`, кеширование относительных `require`/`import`, автозакрытие `` `` ``, `${}`, скобок, кавычек и `<>` для дженериков/JSX.
- **HTML ([HtmlLanguageSupport.hpp](HtmlLanguageSupport.hpp))**: `.html`, `.htm`, `.xhtml`, `.svg`, `.xml` — подсветка тегов, атрибутов, значений, комментариев `<!-- ... -->`, сущностей `&amp;`, а также встроенных блоков `<style>` (через `CssLanguageSupport`) и `<script>` (через `JsLanguageSupport`); автозакрытие `<>`, кавычек после `=` и парных закрывающих тегов `</tag>` при закрытии открывающего тега (кроме void-тегов `br`, `img`, `input` и др.).
- **CSS ([CssLanguageSupport.hpp](CssLanguageSupport.hpp))**: `.css`, `.scss`, `.less` — подсветка селекторов, `@`-правил, свойств, значений с единицами измерения, hex-цветов, `!important` и комментариев; автозакрытие `{}`, `()`, `[]`, кавычек.

### 9. Нумерация строк, структура папок и расширенная поддержка языков
- **Структура каталогов проекта**:
  - `core/` — [core/FontAtlas.hpp](core/FontAtlas.hpp), [core/VulkanUIEngine.hpp](core/VulkanUIEngine.hpp), [core/UIShaders_spv.hpp](core/UIShaders_spv.hpp), [core/stb_truetype.h](core/stb_truetype.h).
  - `ui/` — [ui/UIConsoleTextBox.hpp](ui/UIConsoleTextBox.hpp), [ui/UIFileExplorer.hpp](ui/UIFileExplorer.hpp).
  - `terminal/` — [terminal/TerminalSession.hpp](terminal/TerminalSession.hpp).
  - `languages/` — [languages/ILanguageSupport.hpp](languages/ILanguageSupport.hpp) и модули языков.
- **Нумерация строк в редакторе ([ui/UIConsoleTextBox.hpp](ui/UIConsoleTextBox.hpp))**:
  - В режиме редактирования файлов (`showLineNumbers_ = true`) слева отображается колонка номеров строк (`gutterWidth`), текущая строка подсвечивается (`#F1FA8C`), учтена в координатах клика и горизонтального скроллинга.
- **Новые модули языков (`languages/`)**:
  - **XML** (расширен [languages/HtmlLanguageSupport.hpp](languages/HtmlLanguageSupport.hpp)): `.xml`, `.xaml`, `.vcxproj`, `.csproj`, `.props`, `.targets`, `.filters`, `.config`, `.plist`, теги `<?xml ... ?>`.
  - **JSON** ([languages/JsonLanguageSupport.hpp](languages/JsonLanguageSupport.hpp)): `.json`, `.jsonc` — ключи, строки, числа, `true`/`false`/`null`, комментарии.
  - **YAML / TOML** ([languages/ConfigLanguageSupport.hpp](languages/ConfigLanguageSupport.hpp)): `.yml`, `.yaml`, `.toml`, `.ini`, `.cfg`, `.conf` — секции `[...]`, ключи, значения, булевы флаги, комментарии.
  - **Markdown** ([languages/MarkdownLanguageSupport.hpp](languages/MarkdownLanguageSupport.hpp)): `.md`, `.markdown` — заголовки `#`, блоки кода `` ``` `` и `` ` ``, жирный текст `**...**`, ссылки `[...](...)`, цитаты `>`, списки.
  - **GLSL / HLSL** ([languages/ShaderLanguageSupport.hpp](languages/ShaderLanguageSupport.hpp)): `.glsl`, `.vert`, `.frag`, `.comp`, `.geom`, `.tesc`, `.tese`, `.hlsl`, `.hlsli`, `.fx`, `.fxh`.
  - **Shell / Bash / PowerShell / CMake** ([languages/ShellLanguageSupport.hpp](languages/ShellLanguageSupport.hpp)): `.sh`, `.bash`, `.zsh`, `.bashrc`, `.zshrc`, `.profile`, `.ps1`, `.psm1`, `.psd1`, `.cmake`, `CMakeLists.txt` (через `supportsFile`).
  - **SQL** ([languages/SqlLanguageSupport.hpp](languages/SqlLanguageSupport.hpp)): `.sql`.
  - **Assembler** ([languages/AsmLanguageSupport.hpp](languages/AsmLanguageSupport.hpp)): `.asm`, `.s`, `.inc`, `.nasm`, `.masm`.

### 10. Команды редактирования кода, автоотступ, Undo, мультикурсор и блочное выделение
- **Комментирование кода `Ctrl + /` ([ui/UIConsoleTextBox.hpp](ui/UIConsoleTextBox.hpp), [languages/ILanguageSupport.hpp](languages/ILanguageSupport.hpp))**:
  - Поддержка `CommentStyle` (`linePrefix`, `blockStart`, `blockEnd`) во всех языковых модулях.
  - Если выделена часть строки и язык поддерживает блочные/внутристрочные комментарии (`/* ... */`, `<!-- ... -->`), комментируется только выделенный фрагмент; иначе комментируется вся строка (или все выделенные строки с общим минимальным отступом).
- **Умный автоотступ по `Enter`**:
  - Переносит точный текущий отступ строки (пробелы и табуляции, например 2 табуляции вместо 1).
  - В языках с блоками/отступами (`C++`, `JS`, `CSS`, `GLSL/HLSL`, `Python`, `HTML/XML`, `JSON`, `Shell/CMake`) добавляет дополнительный уровень отступа после `{`, `(`, `[`, `:` или между парными `{}` / `<>...</>` с переносом закрывающей скобки/тега.
- **Отмена действий `Ctrl + Z`**:
  - Стек `undoStack_` глубиной до `64` операций с восстановлением текста, выделения, позиции курсора и переподсветкой синтаксиса.
- **Мультикурсор `Ctrl + D`**:
  - Выделяет все одинаковые вхождения слова под курсором (или выделенного фрагмента) по всему файлу без привязки к синтаксису и **без смещения камеры**; ввод текста, `Backspace`, `Delete`, `Enter` и вставка применяются ко всем курсорам одновременно (`Esc` сбрасывает лишние курсоры).
- **Блочное выделение `Shift + Alt`**:
  - Работает как с клавишами навигации (`Shift + Alt + стрелки / Home / End`), так и с мышью (`Shift + Alt + клик/перетаскивание`).
  - Корректно обрабатывает строки разной длины (прямоугольная колонка сохраняется, а операции копирования/ввода/удаления ограничиваются реальной длиной каждой строки).

### 11. Поиск (`Ctrl + F`), Замена (`Ctrl + H`) и быстрый Regex-движок
- **Быстрый линейный движок регулярных выражений ([core/FastRegex.hpp](core/FastRegex.hpp))**:
  - Написан собственный Thompson NFA движок по `std::u32string_view`, работающий за гарантированное линейное время $O(N \cdot M)$ без экспоненциального backtracking-а `std::regex`.
  - Поддерживает литералы, `.`, `^`/`$`, `\d`/`\D`/`\w`/`\W`/`\s`/`\S`, классы `[...]` и `[^...]`, группы `(...)`, альтернативы `|`, квантификаторы `*`, `+`, `?` (включая ленивые `*?`, `+?`, `??`) и регистронезависимый режим.
- **Панель поиска и замены ([main.cpp](main.cpp), [ui/UIConsoleTextBox.hpp](ui/UIConsoleTextBox.hpp))**:
  - `Ctrl + F` открывает однострочную панель поиска внизу области редактора файла (и закрывается вместе с ним по `Ctrl + X`, либо по `Esc` / `[x]`).
  - Кнопки слева от поля поиска: `[^]` (предыдущее совпадение), `[v]` (следующее), `[Aa]` (учёт регистра), `[W]` (поиск целых слов), `[.*]` (регулярные выражения через `FastRegex`), `[x]` (закрыть); справа отображается счётчик `текущее/всего`.
  - Найденные фрагменты подсвечиваются отдельным **read-only** слоем (`searchMatches_`), поэтому обычный ввод текста не стирает все найденные фрагменты.
  - `Ctrl + H` открывает вторую однострочную панель замены с ASCII-кнопками слева: `[->]` (заменить первое/текущее, также `Enter`) и `[*>]` (заменить все, также `Ctrl + Alt + Enter`). Все замены поддерживают отмену по `Ctrl + Z`.
  - Кнопки и поля ввода поиска/замены оформлены без рамок с оранжевым маркером `>` (`#FFB86C`), а однострочный режим (`singleLineMode_`) центрирует строку по вертикали без вертикального скролла.

### 12. Верхняя панель открытых файлов (вкладки)
- **Компонент вкладок ([ui/UITabBar.hpp](ui/UITabBar.hpp), [main.cpp](main.cpp))**:
  - Фиксированная высота (`tabBarHeight()`), не растягивается, занимает всю ширину рабочей области.
  - Максимальная ширина вкладки вынесена в константу `UITabBar::kMaxTabWidth = 250.0f`; слишком длинные названия обрезаются с `...`.
  - Каждая вкладка содержит имя файла и ASCII-крестик `x` справа для закрытия.
  - По умолчанию вкладки не имеют обводки; обводка `1px` (`#FF79C6`) появляется только у активной вкладки.
  - При переключении вкладки синхронизируется выделенный файл в проводнике (`UIFileExplorer::setSelectedPath`) и сохраняется полное состояние каждой открытой вкладки (`OpenTab`: текст, статус, `modified`, стек Undo `undoStack`, позиция каретки, выделение и скролл).
  - Несохранённые изменения отображаются символом `*` на вкладке (`#FFB86C`).
  - Высота панели вкладок (`lineHeight + 16px`) выровнена с заголовком проводника (`UIFileExplorer`), а в `TextEncoding::utf8ToUtf32` отфильтровывается ведущий UTF-8 BOM (`U+FEFF`).
  - Горячие клавиши вкладок:
    - `Ctrl + W` — сохранить (при изменениях) и закрыть текущую вкладку.
    - `Ctrl + Tab` / `Ctrl + Shift + Tab` — переключение вкладок вперёд / назад.
    - `Alt + Tab` — переключение вкладок по истории последнего обращения (MRU) без зацикливания между двумя файлами при удержании `Alt`.
    - `Ctrl + Shift + S` — сохранить все изменённые вкладки.
    - `Ctrl + Shift + W` — сохранить все и закрыть все вкладки.
    - `Ctrl + Shift + X` — закрыть все вкладки без сохранения.
  - При совпадении имён файлов у разных вкладок автоматически добавляются имена родительских папок вверх по иерархии до тех пор, пока названия не станут уникальными или пока длина не упрётся в `kMaxTabWidth`.
  - Прокрутка колеса мыши внутри панели вкладок скроллит её по горизонтали.

### 13. Контекстное меню проводника, буфер обмена Windows и Drag-and-Drop
- **Буфер обмена Windows для файлов ([core/ClipboardFiles.hpp](core/ClipboardFiles.hpp))**:
  - Поддержка `CF_HDROP` + `CFSTR_PREFERREDDROPEFFECT` (`DROPEFFECT_COPY` / `DROPEFFECT_MOVE`), благодаря чему скопированные или вырезанные в `macro` файлы/папки можно вставить в Проводник Windows через `Ctrl + V` (и наоборот — вставить файлы из Проводника в `macro`).
- **Контекстное меню ПКМ и inline-редактирование ([ui/UIFileExplorer.hpp](ui/UIFileExplorer.hpp))**:
  - Правый клик по файлу/папке открывает английское контекстное меню (`Copy`, `Cut`, `New >` с подменю `File` / `Folder`, `Rename`, `Delete`, `Paste`) в прямоугольнике с внутренней линией-рамкой `1px` (отступ `4px` от внешнего края, без нахлёста выделения на рамку).
  - Вырезанные файлы визуально приглушаются (`alpha = 0.42`), а при возврате фокуса в окно проводник обновляется.
  - Если выбрана папка — новый объект создаётся внутри неё; если файл — рядом в той же папке.
  - При создании и переименовании прямо вместо имени файла открывается однострочное поле ввода (`inlineEditBox_`); изменения сохраняются по `Enter` или при потере фокуса (`Esc` — отмена).
- **Клавиатурные команды проводника (только при фокусе на панели файлов)**:
  - `Ctrl + C` (копировать), `Ctrl + X` (вырезать), `Ctrl + V` (вставить), `Ctrl + N` (создать файл), `F2` (переименовать), `Delete` (удалить).
- **Drag-and-Drop с отображением пустого места и автоскроллом**:
  - В проводнике ([ui/UIFileExplorer.hpp](ui/UIFileExplorer.hpp)): зажатие ЛКМ позволяет перенести файл или папку в другую папку с отображением пустой строки-зазора на месте вставки и автоскроллом у верхнего/нижнего края.
  - Во вкладках ([ui/UITabBar.hpp](ui/UITabBar.hpp)): зажатие ЛКМ позволяет менять порядок вкладок с отображением пустого места на целевой позиции и автоскроллом у левого/правого края.

---

## Руководство: как добавить поддержку нового языка программирования

Чтобы добавить подсветку синтаксиса, автозаполнение, комментирование и автоотступ для нового языка:

### Шаг 1. Создайте модуль в `languages/`
Создайте заголовочный файл `languages/<Name>LanguageSupport.hpp`, унаследовав класс от `ILanguageSupport` из [languages/ILanguageSupport.hpp](languages/ILanguageSupport.hpp) и подключив общие утилиты `LangUtils` и цвета `hexColor` из [core/FontAtlas.hpp](core/FontAtlas.hpp):

```cpp
#pragma once
#include "languages/ILanguageSupport.hpp"
#include "core/FontAtlas.hpp"

class MyLangSupport final : public ILanguageSupport {
public:
    std::string_view name() const override { return "MyLang"; }

    // 1. Расширения файлов (в нижнем регистре с точкой)
    bool supportsExtension(std::string_view extLower) const override {
        return extLower == ".ml" || extLower == ".mylang";
    }

    // Опционально: если нужно сопоставлять по имени файла (например, Makefile, CMakeLists.txt)
    // bool supportsFile(const std::filesystem::path& filePath) const override { ... }

    // 2. Подсветка синтаксиса (вызывается редактором с debounce 180 мс)
    void highlightDocument(const std::vector<std::u32string>& lines,
                           std::vector<std::vector<glm::vec4>>& outColors,
                           const glm::vec4& defaultColor) override {
        outColors.resize(lines.size());
        for (size_t i = 0; i < lines.size(); ++i) {
            outColors[i].assign(lines[i].size(), defaultColor);
        }
        // Используйте LangUtils::fillRange(outColors[row], start, end, hexColor(0x...))
    }

    // 3. Контекстное автозакрытие скобок/кавычек/тегов при вводе символа
    AutoPairResult onCharInput(char32_t ch, const std::u32string& line, size_t col,
                               const std::vector<std::u32string>& allLines, size_t row) const override {
        // Для стандартных (), [], {}, "", '' можно вызвать LangUtils::simpleBracketQuotePair(...)
        return LangUtils::simpleBracketQuotePair(ch, line, col, false, false);
    }

    // 4. Удаление пустой пары по Backspace
    bool onBackspacePair(const std::u32string& line, size_t col) const override {
        return col > 0 && col < line.size() && LangUtils::isEmptyPair(line[col - 1], line[col]);
    }

    // 5. Стиль комментариев для Ctrl + /
    CommentStyle commentStyle() const override {
        return { "//", "/*", "*/" }; // linePrefix, blockStart, blockEnd
    }

    // 6. Умный автоотступ по Enter (опционально)
    bool supportsAutoIndent() const override { return true; }
    bool shouldIncreaseIndent(const std::u32string& lineBeforeCaret) const override {
        return LangUtils::endsWithBraceOrParen(lineBeforeCaret);
    }
    bool isBetweenIndentPair(const std::u32string& before, const std::u32string& after) const override {
        return LangUtils::isBetweenBraces(before, after);
    }
};
```

### Шаг 2. Опционально — контекст файла и кеширование импортов
Если язык поддерживает `#include` / `import` / `require`, переопределите `setFileContext(filePath, includeDirs)`:
- Редактор автоматически передаёт путь к открытому файлу и директории поиска.
- Для производительности кешируйте распарсенные внешние файлы по паре `(canonical_path, last_write_time)` (см. пример в [languages/CppLanguageSupport.hpp](languages/CppLanguageSupport.hpp) и [languages/PythonLanguageSupport.hpp](languages/PythonLanguageSupport.hpp)).

### Шаг 3. Зарегистрируйте модуль в `main.cpp` и проекте
1. Подключите `#include "languages/MyLangSupport.hpp"` в [main.cpp](main.cpp).
2. Зарегистрируйте его при старте в `main()`:
   ```cpp
   state.languageRegistry.registerLanguage(std::make_shared<MyLangSupport>());
   ```
3. Добавьте файл в [macro.vcxproj](macro.vcxproj) и [macro.vcxproj.filters](macro.vcxproj.filters) (фильтр `Файлы заголовков\languages`).

> **Правило сопровождения:** все последующие изменения в проекте обязательно фиксировать в `AGENTS.md`.

## Сборка
```powershell
& "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe" "..\macro.sln" /p:Configuration=Debug /p:Platform=x64 /m
& "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe" "..\macro.sln" /p:Configuration=Release /p:Platform=x64 /m
```
