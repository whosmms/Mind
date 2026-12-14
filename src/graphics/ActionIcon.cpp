#include "graphics/ActionIcon.h"
#include <QHash>
#include <QPainter>
#include <QSvgRenderer>
#include <array>
namespace lingya
{
QIcon chromeIcon(Glyph glyph, bool onDarkSurface)
{
    // 自绘 SVG 路径共用 24 像素坐标、圆端点与线宽，直接渲染无需图标引擎插件。
    static constexpr std::array paths{
        "M12 21V14C11 8 7 6 3 6C3 14 6 18 12 18M12 15C12 8 16 4 21 3C21 10 18 15 12 15", // Leaf
        "M5 3H14L19 8V21H5ZM14 3V8H19M9 14H15M12 11V17",                                 // File
        "M3 18V5H10L12 8H20V10M3 19L6 10H22L18 19Z",                                     // Open
        "M4 3H17L20 6V21H4ZM8 3V9H16V3M8 21V14H16V21",                                   // Save
        "M4 12V21H20V12M12 15V3M7 8L12 3L17 8",                                          // Export
        "M3 4H21V20H3ZM8 12H16M12 8V16",                                                 // Add
        "M2 9H8V15H2ZM8 12H13V5H20M13 12V18H17M20 15V21M17 18H23",                       // Branch
        "M3 4H9V10H3ZM3 15H9V21H3ZM9 7H15V18H9M18 7H23M20.5 4.5V9.5",                    // Sibling
        "M4 16L16 4L20 8L8 20L3 21ZM13 7L17 11",                                         // Edit
        "M3 6H21M9 3H15M6 6L7 21H17L18 6M10 10V17M14 10V17",                             // Delete
        "M8 4L3 9L8 14M3 9H13C23 9 23 20 12 20",                                         // Undo
        "M16 4L21 9L16 14M21 9H11C1 9 1 20 12 20",                                       // Redo
        "M8 8H21V21H8ZM16 5V3H3V16H5",                                                   // Copy
        "M6 14A3 3 0 1 0 6.01 14M18 14A3 3 0 1 0 18.01 14M7 15L19 3M17 15L5 3",          // Cut
        "M8 5H4V21H20V5H16M8 3H16V7H8ZM8 12H16M8 16H14",                                 // Paste
        "M9 15L15 9M8 11L5 14A4 4 0 0 0 11 20L14 17M10 7L13 4A4 4 0 0 1 19 10L16 13",    // Link
        "M8 3H3V8M16 3H21V8M21 16V21H16M8 21H3V16M7 10H17M7 14H14",                      // Frame
        "M4 3H20V21H4ZM8 8H16M8 12H16M8 16H13",                                          // Note
        "M3 3H12L22 13L13 22L3 12ZM7 7H8V8H7Z",                                          // Tag
        "M12 3A9 9 0 1 0 12 21C17 21 12 16 16 15C23 15 22 4 12 3ZM7 10H8M10 7H11M15 7H16", // Style
        "M3 9V3H9M15 3H21V9M21 15V21H15M9 21H3V15",                                        // Fit
        "M12 5A7 7 0 1 0 12.01 5M12 2V7M12 17V22M2 12H7M17 12H22",                         // Locate
        "M10 3A7 7 0 1 0 10.01 3M15 15L21 21M6 10H14M10 6V14",                             // ZoomIn
        "M10 3A7 7 0 1 0 10.01 3M15 15L21 21M6 10H14",                        // ZoomOut
        "M3 4V19H7M3 6H7M3 12H7M10 6H21M10 12H19M10 19H21",                   // Outline
        "M4 3H20V21H4ZM7 10L9 12L13 8M7 16H17",                               // Task
        "M3 5L12 8L21 5V18L12 21L3 18ZM12 8V21",                              // Review
        "M12 2L20 5V12Q20 18 12 22Q4 18 4 12V5ZM8 12L11 15L16 9",             // Check
        "M9 2H15V7H9ZM12 7V12M5 16V12H19V16M2 16H8V21H2ZM16 16H22V21H16Z",    // Flow
        "M12 3A4 4 0 1 0 12.01 3M4 21C4 11 20 11 20 21",                      // Account
        "M3 3H11V11H3ZM14 3H21V8H14ZM3 14H11V21H3ZM14 11H21V21H14Z",          // Templates
        "M9 3A6 6 0 1 0 9.01 3M13 13L21 21M3 20H10M7 17L10 20L7 23",          // Search
        "M5 5A2 2 0 1 0 5.01 5M19 15A2 2 0 1 0 19.01 15M7 7C18 7 6 17 17 17", // Relation
        "M3 3H8V8H3ZM16 16H21V21H16ZM8 5H13V18H16M11 15L14 18L11 21",         // Edge
        "M8 3V21M16 3V21M3 8H21M3 16H21M10 11H14V15H10Z",                     // Grid
        "M2 4H22M4 5V16H20V5M12 16V20M7 22L12 19L17 22M10 8L15 10L10 13Z",    // Presentation
        "M3 4H21V16H10L5 21V16H3ZM7 9H17M7 12H13",                            // Comment
        "M3 4H21V20H3ZM4 17L9 11L13 15L16 12L21 17M15 8H16",                  // Image
        "M2 7H9V16H2ZM9 11H12M12 4H22V18H12ZM13 15L16 10L19 13L21 11",        // NodeImage
        "M3 5H16V15H3ZM7 18H20V8M6 9H12",                                     // Cards
        "M3 4H21V20H3ZM14 4V20M16 8H19M16 12H19",                             // Panel
        "M3 4H21V20H3ZM3 9H21M3 14H21M10 9V20",                               // Table
        "M4 3H16V8M4 3V21H12M7 8H12M7 12H10M12 17L19 10L22 13L15 20L11 21Z",  // TaskEdit
        "M4 4H16V9M4 4V20H12M7 9L9 11L12 7M17 13V21M13 17H21",                // NewTask
        "M3 3H15V12H3ZM5 17H21M8 15V19M10 21H21",                             // FlowProperties
        "M12 3L14 9L20 11L14 13L12 19L10 13L4 11L10 9ZM19 2V6M17 4H21",       // AI
        "M5 3H16L20 7V21H5ZM15 3V8H20M8 12H16M8 15H16M8 18H13",               // Draft
        "M3 3H17V16H3ZM7 20H21V7M7 9H13M10 6V12",                             // Sheet
        "M4 6H20V18H4ZM8 12H16",                                              // Fold
        "M3 10L12 3L21 10V21H15V14H9V21H3Z",
        "M3 11A9 9 0 1 1 5 18M3 5V11H9M12 7V12L16 14",
        "M7 19A5 5 0 0 1 6 9A7 7 0 0 1 19 10A4.5 4.5 0 0 1 18 19Z",
        "M3 7H7M12 7H21M3 17H13M18 17H21M7 7A2.5 2.5 0 1 0 12 7A2.5 2.5 0 1 0 7 7M13 17A2.5 2.5 0 "
        "1 0 18 17A2.5 2.5 0 1 0 13 17",
    };
    static QHash<int, QIcon> cache;
    const int index = static_cast<int>(glyph);
    const int key = index * 2 + int(onDarkSurface);
    if (cache.contains(key))
        return cache.value(key);
    QIcon icon;
    for (const bool disabled : {false, true})
    {
        const QByteArray svg =
            QByteArray("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24'><path "
                       "fill='none' stroke='") +
            (onDarkSurface ? (disabled ? "#77968A" : "#C9F4E3")
                           : (disabled ? "#92A39B" : "#398A70")) +
            "' stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round' d='" +
            paths.at(glyph == Glyph::Redo ? static_cast<int>(Glyph::Undo) : index) + "'/></svg>";
        QSvgRenderer renderer(svg);
        for (int ratio : {1, 2, 3})
        {
            QPixmap pixmap(24 * ratio, 24 * ratio);
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            renderer.render(&painter);
            painter.end();
            if (glyph == Glyph::Redo)
                pixmap = QPixmap::fromImage(pixmap.toImage().mirrored(true, false));
            pixmap.setDevicePixelRatio(ratio);
            icon.addPixmap(pixmap, disabled ? QIcon::Disabled : QIcon::Normal);
        }
    }
    cache.insert(key, icon);
    return icon;
}
} // namespace lingya
