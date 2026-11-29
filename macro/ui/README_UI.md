# Macro UI Library (`VulkanUIEngine` + `UIKit`)

Универсальная заголовочная (`header-only`) 2D UI-библиотека на **C++20 + Vulkan 1.3 + GLFW 3.4 + GLM + stb_truetype**, выделенная так, чтобы её можно было легко переносить и переиспользовать в других десктопных проектах.

---

## 1. Архитектура и слои библиотеки

Библиотека разделена на три независимых уровня:

### Уровень 1 — Шрифтовой атлас ([`core/FontAtlas.hpp`](../core/FontAtlas.hpp))
- Растеризует моноширинный `.ttf` шрифт через `stb_truetype` в одноканальный атлас `R8_UNORM` (`1024x1024`).
- Резервирует белый `4x4` тексель (`whiteUV()`) для рендеринга залитых прямоугольников, линий и рамок в одном draw-call с текстом.
- Утилиты текста и цветов: `hexColor(0xRRGGBB)`, `TextEncoding::utf8ToUtf32`, `utf32ToUtf8`, `pathToUtf8`, `utf8ToPath`.

### Уровень 2 — Vulkan 2D-рендерер ([`core/VulkanUIEngine.hpp`](../core/VulkanUIEngine.hpp))
- **`VulkanUIEngine`**: инициализирует Vulkan, swapchain, pipeline с alpha-blending, динамический vertex buffer и отправляет батчи в GPU (`renderFrame`).
- **`UIRenderer`**: немедленный API для рисования:
  - `drawRect(x, y, w, h, color)` — заливка прямоугольника;
  - `drawRectOutline(x, y, w, h, thickness, color)` — рамка заданной толщины;
  - `drawText(u32string_view, x, baselineY, color)` — вывод текста;
  - `pushScissor(x, y, w, h)` / `popScissor()` — **стек ножниц (scissor)** с автоматическим пересечением областей родителя и дочерних элементов (`setScissor`/`resetScissor` также сохранены).

### Уровень 3 — Дерево блоков, относительная вёрстка и Z-order маршрутизация ([`ui/UIKit.hpp`](UIKit.hpp))
- **`uikit::UIBlock`** — базовый узел UI-иерархии:
  - **Дерево родитель–ребёнок**: `addChild(child)`, `removeChild(child)`, `clearChildren()`, `parent()`, `children()`.
  - **Позиционирование и размеры от родителя**:
    - `setPosition(relX, relY)` — координаты относительно `contentBounds()` родителя;
    - `setAnchor(UIAnchor::TopLeft | TopRight | BottomLeft | BottomRight)` — привязка к углам родителя;
    - `setSize(w, h)`, `setSizeFraction(pctW, pctH)` (доля от ширины/высоты родителя), `setFillParent(fillW, fillH)`;
    - `setPadding(UIEdges)`, `setLayoutMode(UILayoutMode::None | VStack | HStack, gap)`;
    - `arrange(...)` / `arrangeAsRoot(winW, winH, atlas)` рекурсивно пересчитывает `globalBounds()` и `contentBounds()` всех дочерних элементов от родителя.
  - **Z-order и отсечение**: `setZIndex(int)`, `setClipChildren(bool)`, `setVisible(bool)`, `setBlocksInputBelow(bool)`.
- **`uikit::UIRoot`** — корневой диспетчер:
  - Гарантирует, что события курсора (`dispatchMouseMove`, `dispatchMouseButton`, `dispatchScroll`) и состояние `hovered_` срабатывают **только на самом верхнем элементе** под курсором (обратный обход по `zIndex` и порядку отрисовки).
  - Управляет активным оверлеем (`setActiveOverlay`): пока открыт оверлей/выпадающий список/модалка, элементы под ним **не получают hover-подсветку и клики**, а клик вне оверлея закрывает его и поглощает событие.
- **Готовые виджеты из `UIKit.hpp`**:
  - `uikit::UIPanel` — контейнер с фоном, рамкой, отступами и авторазмещением `VStack` / `HStack`;
  - `uikit::UILabel` — текстовая метка с автообрезкой по ширине блока;
  - `uikit::UIButton` — кнопка (плоская, с рамкой или с рамкой только при наведении, `onClick`);
  - `uikit::UIDropdown` + утилиты `computeDropdownLayout` / `hitTestDropdownItem` / `renderDropdownOverlay` — выпадающий список с автоматическим рендерингом поверх сцены;
- **Специализированные готовые компоненты в `ui/`**:
  - `UIConsoleTextBox` — однострочное и многострочное поле ввода / редактор кода / консоль;
  - `UIPathPickerModal` — модальное окно выбора папки/файла;
  - `UICompletionPopup` — всплывающий список автодополнения;
  - `UITabBar`, `UIFileExplorer`, `UIProjectModal`, `UISettingsModal`.

---

## 2. Как перенести в другой проект

1. Скопируйте в ваш проект файлы:
   - `core/FontAtlas.hpp`, `core/stb_truetype.h`, `core/UIShaders_spv.hpp`, `core/VulkanUIEngine.hpp`
   - `ui/UIKit.hpp` (и при необходимости нужные компоненты из `ui/`, например `UIConsoleTextBox.hpp`, `UIPathPickerModal.hpp`).
2. Подключите зависимости проекта: **Vulkan SDK**, **GLFW 3.4**, **GLM** (C++20).
3. Подготовьте шейдеры (или используйте встроенный `UIShaders_spv.hpp` с `shaders/ui.vert` и `shaders/ui.frag`).

---

## 3. Пример использования `UIKit`

```cpp
#include "core/VulkanUIEngine.hpp"
#include "ui/UIKit.hpp"

// 1. Создание дерева интерфейса с расчётом координат от родителя
uikit::UIRoot ui;

auto panel = std::make_shared<uikit::UIPanel>();
panel->setPosition(20.0f, 20.0f);
panel->setSize(320.0f, 200.0f);
panel->setPadding(uikit::UIEdges::all(12.0f));
panel->setLayoutMode(uikit::UILayoutMode::VStack, 8.0f);
ui.root()->addChild(panel);

auto title = std::make_shared<uikit::UILabel>("Settings", uikit::defaultTheme().textWarning);
title->setFillParent(true, false);
title->setSize(0.0f, 24.0f);
panel->addChild(title);

auto btn = std::make_shared<uikit::UIButton>();
btn->text = "Build Project";
btn->setFillParent(true, false);
btn->setSize(0.0f, 28.0f);
btn->drawBorder = true;
btn->onClick = []() { /* действие */ };
panel->addChild(btn);

auto dropdown = std::make_shared<uikit::UIDropdown>();
dropdown->setFillParent(true, false);
dropdown->setSize(0.0f, 28.0f);
dropdown->items = { { "debug", "Debug" }, { "release", "Release" } };
dropdown->selectedIndex = 0;
panel->addChild(dropdown);

// 2. В обработчиках GLFW:
// cursorPosCallback: ui.dispatchMouseMove(mx, my, fontAtlas, now);
// mouseButtonCallback: ui.dispatchMouseButton(win, btn, act, mx, my, fontAtlas, now);
// scrollCallback: ui.dispatchScroll(dx, dy, mx, my, fontAtlas);

// 3. В цикле кадра:
ui.layout(static_cast<float>(winW), static_cast<float>(winH), fontAtlas);
ui.render(renderer, now);
```
