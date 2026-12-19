#include "card_print_export.hpp"
#include <QBuffer>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPainterStateGuard>
#include <QPdfWriter>
#include <QRegion>
#include <QSvgRenderer>
#include <QTemporaryFile>
#include <QXmlStreamReader>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <stdexcept>

namespace card_print {
namespace {
constexpr double geometry_tolerance_mm = 0.000001;

double number(const QJsonObject& object, const char* key) {
    const auto value = object[key];
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        throw std::runtime_error("invalid print plan number");
    return value.toDouble();
}
int integer(const QJsonObject& object, const char* key, int minimum, int maximum) {
    const auto value = number(object, key);
    if (value != std::floor(value) || value < minimum || value > maximum)
        throw std::runtime_error("invalid print plan count");
    return int(value);
}
QRectF rect(const QJsonObject& object) {
    const QRectF result(
        number(object, "x"),
        number(object, "y"),
        number(object, "width"),
        number(object, "height")
    );
    if (result.width() <= 0 || result.height() <= 0 || !std::isfinite(result.right())
        || !std::isfinite(result.bottom()))
        throw std::runtime_error("invalid print rectangle");
    return result;
}
QRectF expanded(const QRectF& rectangle, double margin) {
    return rectangle.adjusted(-margin, -margin, margin, margin);
}
bool contains(const QRectF& outer, const QRectF& inner) {
    return expanded(outer, geometry_tolerance_mm).contains(inner);
}
bool close(double a, double b) {
    return std::abs(a - b) <= geometry_tolerance_mm;
}
bool intersectsInterior(const QRectF& a, const QRectF& b) {
    const auto overlap = a.intersected(b);
    return overlap.width() > geometry_tolerance_mm && overlap.height() > geometry_tolerance_mm;
}
QRect nearestPixels(const QRectF& rectangle) {
    // Choose the same side of a half-pixel tie for numerically equivalent shared edges.
    const auto edge = [](double pixel) { return qRound(pixel + 0.0000001); };
    const int left = edge(rectangle.left());
    const int top = edge(rectangle.top());
    return QRect(left, top, edge(rectangle.right()) - left, edge(rectangle.bottom()) - top);
}
// A positive-bleed back is a generated, full-canvas solid or raster face. Qt's SVG
// symbol viewport uses ReplaceClip, so a nested cover image can otherwise escape
// the print plan's ink clip. Read this small pinned SVG contract and normalize its
// raster primitive once when preparing the document.
constexpr qint64 max_back_image_bytes = 80 * 1024 * 1024;
constexpr qint64 max_back_image_pixels = 128 * 1024 * 1024;
struct BackFace {
    QRectF canvas, image_rect;
    QColor background;
    QByteArray png;
    bool cover = false;
};
void requireBackFace(bool valid) {
    if (!valid)
        throw std::runtime_error("invalid shared back SVG for bleed");
}
void nextSvgToken(QXmlStreamReader& xml) {
    do {
        xml.readNext();
    } while (xml.isStartDocument() || xml.isWhitespace());
}
void svgStart(QXmlStreamReader& xml, const char* name) {
    nextSvgToken(xml);
    requireBackFace(
        xml.isStartElement() && xml.name() == QLatin1StringView(name)
        && xml.namespaceUri() == u"http://www.w3.org/2000/svg"
    );
}
void svgEnd(QXmlStreamReader& xml, const char* name) {
    nextSvgToken(xml);
    requireBackFace(xml.isEndElement() && xml.name() == QLatin1StringView(name));
}
double svgNumber(QStringView text) {
    bool ok = false;
    const double result = text.toDouble(&ok);
    requireBackFace(ok && std::isfinite(result) && std::abs(result) <= 524288);
    return result;
}
QRectF svgRect(const QXmlStreamAttributes& attributes, bool positioned = true) {
    const QRectF result(
        positioned ? svgNumber(attributes.value(u"x")) : 0,
        positioned ? svgNumber(attributes.value(u"y")) : 0,
        svgNumber(attributes.value(u"width")),
        svgNumber(attributes.value(u"height"))
    );
    requireBackFace(result.width() > 0 && result.height() > 0);
    return result;
}
void checkViewBox(QStringView viewBox, const QRectF& canvas) {
    const auto values = viewBox.toString().split(' ', Qt::SkipEmptyParts);
    requireBackFace(
        values.size() == 4 && svgNumber(values[0]) == 0 && svgNumber(values[1]) == 0
        && svgNumber(values[2]) == canvas.width() && svgNumber(values[3]) == canvas.height()
    );
}
void readFullCanvasClip(QXmlStreamReader& xml, const QRectF& canvas, QStringView id) {
    requireBackFace(
        xml.isStartElement() && xml.name() == u"clipPath" && xml.attributes().size() == 1
        && xml.attributes().value(u"id") == id
    );
    svgStart(xml, "rect");
    requireBackFace(xml.attributes().size() == 4 && svgRect(xml.attributes()) == canvas);
    svgEnd(xml, "rect");
    svgEnd(xml, "clipPath");
    svgEnd(xml, "defs");
}
void readBackImage(QXmlStreamReader& xml, BackFace& face) {
    const auto attributes = xml.attributes();
    requireBackFace(
        attributes.size() == (face.cover ? 5 : 6)
        && (face.cover || attributes.value(u"clip-path") == u"url(#art)")
    );
    face.image_rect = svgRect(attributes);
    // CardKit serializes the fitted image coordinates to three decimal places.
    constexpr double svgTolerance = 0.0011;
    requireBackFace(
        face.cover ? expanded(face.image_rect, svgTolerance).contains(face.canvas)
                   : expanded(face.canvas, svgTolerance).contains(face.image_rect)
    );
    requireBackFace(
        std::abs(face.image_rect.width() - face.canvas.width()) <= svgTolerance
        || std::abs(face.image_rect.height() - face.canvas.height()) <= svgTolerance
    );
    requireBackFace(
        std::abs(face.image_rect.center().x() - face.canvas.center().x()) <= svgTolerance
        && std::abs(face.image_rect.center().y() - face.canvas.center().y()) <= svgTolerance
    );
    const auto href = attributes.value(u"xlink:href");
    constexpr QStringView prefix(u"data:image/png;base64,");
    requireBackFace(
        href.startsWith(prefix) && href.size() > prefix.size()
        && href.size() - prefix.size() <= (max_back_image_bytes + 2) / 3 * 4
    );
    auto png = QByteArray::fromBase64Encoding(
        href.mid(prefix.size()).toLatin1(),
        QByteArray::AbortOnBase64DecodingErrors
    );
    requireBackFace(
        bool(png) && !png.decoded.isEmpty() && png.decoded.size() <= max_back_image_bytes
    );
    face.png = std::move(png.decoded);
    svgEnd(xml, "image");
}
BackFace parseBackFace(const QByteArray& svg) {
    QXmlStreamReader xml(svg);
    BackFace face;
    svgStart(xml, "svg");
    requireBackFace(xml.attributes().size() == 3);
    face.canvas = svgRect(xml.attributes(), false);
    requireBackFace(
        face.canvas.width() >= 240 && face.canvas.width() <= 2400 && face.canvas.height() >= 240
        && face.canvas.height() <= 2400
    );
    checkViewBox(xml.attributes().value(u"viewBox"), face.canvas);
    svgStart(xml, "desc");
    svgEnd(xml, "desc");
    svgStart(xml, "rect");
    requireBackFace(
        xml.attributes().size() == 3 && svgRect(xml.attributes(), false) == face.canvas
    );
    const auto backgroundAttributes = xml.attributes();
    const auto color = backgroundAttributes.value(u"fill");
    face.background = QColor(color.toString());
    requireBackFace(color.size() == 7 && color.startsWith(u'#') && face.background.isValid());
    svgEnd(xml, "rect");
    svgStart(xml, "defs");
    nextSvgToken(xml);
    if (xml.isStartElement() && xml.name() == u"symbol") {
        face.cover = true;
        const auto attributes = xml.attributes();
        requireBackFace(
            attributes.size() == 7 && attributes.value(u"id") == u"art-viewport"
            && attributes.value(u"overflow") == u"hidden" && svgRect(attributes) == face.canvas
        );
        checkViewBox(attributes.value(u"viewBox"), face.canvas);
        svgStart(xml, "image");
        readBackImage(xml, face);
        svgEnd(xml, "symbol");
        svgEnd(xml, "defs");
        svgStart(xml, "use");
        requireBackFace(
            xml.attributes().size() == 5
            && xml.attributes().value(u"xlink:href") == u"#art-viewport"
            && svgRect(xml.attributes()) == face.canvas
        );
        svgEnd(xml, "use");
        svgStart(xml, "defs");
        svgStart(xml, "clipPath");
    } else if (
        xml.isStartElement() && xml.name() == u"clipPath" && xml.attributes().value(u"id") == u"art"
    ) {
        readFullCanvasClip(xml, face.canvas, u"art");
        svgStart(xml, "image");
        readBackImage(xml, face);
        svgStart(xml, "defs");
        svgStart(xml, "clipPath");
    }
    readFullCanvasClip(xml, face.canvas, u"copy");
    svgStart(xml, "g");
    requireBackFace(
        xml.attributes().size() == 1 && xml.attributes().value(u"clip-path") == u"url(#copy)"
    );
    svgEnd(xml, "g");
    svgEnd(xml, "svg");
    nextSvgToken(xml);
    requireBackFace(xml.isEndDocument() && !xml.hasError());
    return face;
}
int blendedChannel(int source, int backdrop, int alpha, int maximum) {
    return (qint64(source) * alpha + qint64(backdrop) * (maximum - alpha) + maximum / 2) / maximum;
}
bool flattenBackImage(QImage& image, const QColor& background) {
    if (!image.hasAlphaChannel())
        return false;
    bool changed = false;
    if (image.depth() > 32) {
        image = std::move(image).convertToFormat(QImage::Format_RGBA64);
        const auto backdrop = background.rgba64();
        for (int y = 0; y < image.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const auto pixel = row[x];
                if (pixel.alpha() == 65535)
                    continue;
                changed = true;
                row[x] = QRgba64::fromRgba64(
                    blendedChannel(pixel.red(), backdrop.red(), pixel.alpha(), 65535),
                    blendedChannel(pixel.green(), backdrop.green(), pixel.alpha(), 65535),
                    blendedChannel(pixel.blue(), backdrop.blue(), pixel.alpha(), 65535),
                    65535
                );
            }
        }
        requireBackFace(image.reinterpretAsFormat(QImage::Format_RGBX64));
    } else {
        image = std::move(image).convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < image.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const auto pixel = row[x];
                const auto alpha = qAlpha(pixel);
                if (alpha == 255)
                    continue;
                changed = true;
                row[x] = qRgb(
                    blendedChannel(qRed(pixel), background.red(), alpha, 255),
                    blendedChannel(qGreen(pixel), background.green(), alpha, 255),
                    blendedChannel(qBlue(pixel), background.blue(), alpha, 255)
                );
            }
        }
        requireBackFace(image.reinterpretAsFormat(QImage::Format_RGB32));
    }
    return changed;
}
void normalizeBackPng(BackFace& face) {
    QBuffer input(&face.png);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input, "png");
    const auto size = reader.size();
    requireBackFace(
        size.isValid() && !size.isEmpty()
        && qint64(size.width()) * size.height() <= max_back_image_pixels
    );
    auto image = reader.read();
    requireBackFace(!image.isNull() && image.size() == size);
    if (!flattenBackImage(image, face.background))
        return;
    input.close();
    QByteArray opaque;
    QBuffer output(&opaque);
    output.open(QIODevice::WriteOnly);
    requireBackFace(image.save(&output, "PNG") && opaque.size() <= max_back_image_bytes);
    face.png = std::move(opaque);
}
QByteArray svgGeometry(const QRectF& rectangle) {
    return " x=\"" + QByteArray::number(rectangle.x(), 'f', 3) + "\" y=\""
           + QByteArray::number(rectangle.y(), 'f', 3) + "\" width=\""
           + QByteArray::number(rectangle.width(), 'f', 3) + "\" height=\""
           + QByteArray::number(rectangle.height(), 'f', 3) + "\"";
}
QByteArray normalizedBackSvg(const QByteArray& original) {
    auto face = parseBackFace(original);
    if (face.png.isEmpty())
        return original;
    normalizeBackPng(face);
    QByteArray svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" "
                     "xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\""
                     + QByteArray::number(face.canvas.width()) + "\" height=\""
                     + QByteArray::number(face.canvas.height()) + "\" viewBox=\"0 0 "
                     + QByteArray::number(face.canvas.width()) + " "
                     + QByteArray::number(face.canvas.height()) + "\">";
    if (!face.cover) {
        // The now-opaque image already contains its background. Paint only the
        // letterbox strips, with a tiny overlap under the image's interior edge.
        // Drawing the full background under clipped opaque art would introduce a
        // second antialiased white edge in a PDF viewer.
        const auto fill = face.background.name().toLatin1();
        constexpr double overlap = 0.5;
        const auto rect = [&](QRectF area) {
            svg += "<rect" + svgGeometry(area) + " fill=\"" + fill + "\"/>";
        };
        const auto& c = face.canvas;
        const auto& r = face.image_rect;
        if (r.left() > 0.001)
            rect({0, 0, r.left() + overlap, c.height()});
        if (c.right() - r.right() > 0.001)
            rect({r.right() - overlap, 0, c.right() - r.right() + overlap, c.height()});
        if (r.top() > 0.001)
            rect({0, 0, c.width(), r.top() + overlap});
        if (c.bottom() - r.bottom() > 0.001)
            rect({0, r.bottom() - overlap, c.width(), c.bottom() - r.bottom() + overlap});
    }
    svg += "<image" + svgGeometry(face.image_rect) + " xlink:href=\"data:image/png;base64,";
    svg += face.png.toBase64();
    svg += "\"/></svg>";
    return svg;
}
void readBackBleed(
    Slot& slot,
    const QJsonObject& item,
    const QRectF& sheet,
    double halfGap,
    double bleed
) {
    if (bleed == 0 || slot.face != "back") {
        if (item.contains("back_ink_rect_mm") || item.contains("back_render_rect_mm"))
            throw std::runtime_error("unexpected back bleed geometry");
        return;
    }
    const auto trim = expanded(slot.rect_mm, halfGap);
    const auto full = expanded(trim, bleed);
    slot.back_ink_rect_mm = rect(item["back_ink_rect_mm"].toObject());
    slot.back_render_rect_mm = rect(item["back_render_rect_mm"].toObject());
    if (!contains(sheet, slot.back_ink_rect_mm) || !contains(slot.back_ink_rect_mm, trim)
        || !contains(full, slot.back_ink_rect_mm))
        throw std::runtime_error("invalid back ink rectangle");

    // Verify the planner's centered cover of the symmetrical bleed rectangle, including
    // portions clipped by the paper or adjacent trims. A cover may extend beyond the paper.
    const double aspect = slot.content_rect_mm.width() / slot.content_rect_mm.height();
    const auto& render = slot.back_render_rect_mm;
    const auto expectedHeight = std::max(full.height(), full.width() / aspect);
    if (aspect < 0.1 - geometry_tolerance_mm || aspect > 10 + geometry_tolerance_mm
        || !contains(render, slot.back_ink_rect_mm)
        || !close(render.center().x(), trim.center().x())
        || !close(render.center().y(), trim.center().y()) || !close(render.height(), expectedHeight)
        || !close(render.width(), expectedHeight * aspect))
        throw std::runtime_error("invalid back render rectangle");
}
void validateBackInk(const Page& page, double gap, double trimPadding, double bleed) {
    const double exposed = trimPadding + bleed;
    const double shared = std::min(exposed, gap / 2);
    for (const auto& slot : page.placements) {
        bool left = false, right = false, top = false, bottom = false;
        const auto& nominal = slot.rect_mm;
        for (const auto& neighbor : page.placements) {
            if (&neighbor == &slot)
                continue;
            const auto& other = neighbor.rect_mm;
            if (intersectsInterior(slot.back_ink_rect_mm, expanded(other, trimPadding)))
                throw std::runtime_error("back ink crosses a neighboring trim");
            if (close(nominal.center().y(), other.center().y())) {
                left |= close(nominal.left(), other.right() + gap);
                right |= close(nominal.right() + gap, other.left());
            }
            if (close(nominal.center().x(), other.center().x())) {
                top |= close(nominal.top(), other.bottom() + gap);
                bottom |= close(nominal.bottom() + gap, other.top());
            }
        }
        // Each exposed edge must include the requested bleed. Shared edges stop at the
        // midpoint of the physical gap. Validate the supplied clip, then paint it verbatim.
        const auto& ink = slot.back_ink_rect_mm;
        if (!close(ink.left(), nominal.left() - (left ? shared : exposed))
            || !close(ink.right(), nominal.right() + (right ? shared : exposed))
            || !close(ink.top(), nominal.top() - (top ? shared : exposed))
            || !close(ink.bottom(), nominal.bottom() + (bottom ? shared : exposed)))
            throw std::runtime_error("incomplete back ink rectangle");
    }
}
QRectF sharedInkBand(const QRectF& a, const QRectF& b) {
    // Underpaint half a millimetre on either side of a common ink edge. This covers
    // the fractional pixel in ordinary PDF viewers, including at 72 DPI.
    constexpr double overlap = 0.5;
    const double left = std::max(a.left(), b.left());
    const double right = std::min(a.right(), b.right());
    const double top = std::max(a.top(), b.top());
    const double bottom = std::min(a.bottom(), b.bottom());
    if ((close(a.right(), b.left()) || close(b.right(), a.left()))
        && bottom - top > geometry_tolerance_mm)
        return {
            (left + right) / 2 - overlap,
            top - overlap,
            2 * overlap,
            bottom - top + 2 * overlap
        };
    if ((close(a.bottom(), b.top()) || close(b.bottom(), a.top()))
        && right - left > geometry_tolerance_mm)
        return {
            left - overlap,
            (top + bottom) / 2 - overlap,
            right - left + 2 * overlap,
            2 * overlap
        };
    return {};
}
QRectF centeredCover(const QRectF& render, const QRectF& target) {
    const auto center = render.center();
    const double horizontal =
        2 * std::max(center.x() - target.left(), target.right() - center.x()) / render.width();
    const double vertical =
        2 * std::max(center.y() - target.top(), target.bottom() - center.y()) / render.height();
    const double scale = std::max({1.0, horizontal, vertical});
    const auto size = render.size() * scale;
    return {center - QPointF(size.width() / 2, size.height() / 2), size};
}
// A single resident SVG renderer bounds decoded bitmap residency. Consecutive copies reuse it.
class SheetPainter {
  public:
    explicit SheetPainter(const Document& document) : document_(document) {}
    void paint(QPainter& painter, int index, bool preview) {
        if (index < 0 || index >= document_.pages.size())
            throw std::runtime_error("invalid print page");
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.fillRect(QRectF(QPointF(0, 0), document_.sheet_mm), Qt::white);
        const auto& page = document_.pages[index];
        const bool bleedingBack = page.side == "back" && document_.back_bleed_mm > 0;
        if (bleedingBack && !preview)
            paintBackSeams(painter, page);
        for (const auto& slot : page.placements) {
            loadResource(slot);
            const QPainterStateGuard state(&painter);
            if (bleedingBack) {
                if (preview) {
                    // Shared fractional clip edges must snap to the same device pixel. Cover
                    // that raster clip with the SVG viewport rounded outwards, so its own
                    // antialiased border cannot create a hairline even for subpixel bleed.
                    const auto transform = painter.deviceTransform();
                    const auto inkPixels = nearestPixels(transform.mapRect(slot.back_ink_rect_mm));
                    const auto renderPixels =
                        transform.mapRect(slot.back_render_rect_mm).toAlignedRect();
                    painter.resetTransform();
                    painter.setClipRegion(QRegion(inkPixels));
                    renderer_->render(&painter, QRectF(renderPixels));
                } else {
                    // Keep exact physical clipping and vector SVG rendering in the PDF.
                    painter.setRenderHint(QPainter::Antialiasing, false);
                    painter.setClipRect(slot.back_ink_rect_mm);
                    painter.setRenderHint(QPainter::Antialiasing);
                    renderer_->render(&painter, slot.back_render_rect_mm);
                }
            } else {
                painter.setClipRect(slot.rect_mm);
                painter.fillRect(slot.rect_mm, Qt::white);
                renderer_->render(&painter, slot.content_rect_mm);
            }
        }
        // Reflected guides remain a preview reference. Only the front guides are printed
        // when the back artwork crosses the physical trim.
        if (bleedingBack && !preview)
            return;
        QPen cut_lines(
            document_.dashed_cut_grid ? QColor(QStringLiteral("#b0b0b0")) : QColor(Qt::black),
            document_.stroke_mm,
            Qt::SolidLine,
            Qt::FlatCap
        );
        if (document_.dashed_cut_grid) {
            // Dash lengths use physical millimetres in both the preview and PDF painter.
            cut_lines.setDashPattern({1.2 / document_.stroke_mm, 0.8 / document_.stroke_mm});
        }
        painter.setPen(cut_lines);
        painter.drawLines(page.crop_marks);
    }

  private:
    void loadResource(const Slot& slot) {
        const auto& resource = slot.resource_id.isEmpty() ? slot.card_id : slot.resource_id;
        if (loaded_resource_ == resource)
            return;
        renderer_ = std::make_unique<QSvgRenderer>(document_.cards.value(resource));
        if (!renderer_->isValid())
            throw std::runtime_error("invalid card SVG");
        loaded_resource_ = resource;
    }
    void paintBackSeams(QPainter& painter, const Page& page) {
        const auto& placements = page.placements;
        QPainterPath authorizedInk;
        authorizedInk.setFillRule(Qt::WindingFill);
        QVector<QPainterPath> bands(placements.size());
        bool hasSeams = false;
        for (qsizetype i = 0; i < placements.size(); ++i) {
            const auto& ink = placements[i].back_ink_rect_mm;
            authorizedInk.addRect(ink);
            auto& band = bands[i];
            band.setFillRule(Qt::WindingFill);
            for (qsizetype j = i + 1; j < placements.size(); ++j) {
                const auto shared = sharedInkBand(ink, placements[j].back_ink_rect_mm);
                if (!shared.isEmpty()) {
                    band.addRect(shared);
                    hasSeams = true;
                }
            }
        }
        if (!hasSeams)
            return;
        // PDF viewers may antialias two touching vector clips independently, exposing
        // the paper under their shared boundary. Paint only those narrow bands first,
        // constrained to the union of admitted ink so no new physical area receives ink.
        const QPainterStateGuard underpaint(&painter);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setClipPath(authorizedInk);
        for (qsizetype i = 0; i < placements.size(); ++i) {
            const auto& band = bands[i];
            if (band.isEmpty())
                continue;
            loadResource(placements[i]);
            const QPainterStateGuard state(&painter);
            painter.setClipPath(band, Qt::IntersectClip);
            painter.setRenderHint(QPainter::Antialiasing);
            // Very small bleed may require a slightly larger underpaint viewport. Keep
            // the original center and aspect ratio; the exact SVG is painted over it.
            renderer_->render(
                &painter,
                centeredCover(placements[i].back_render_rect_mm, band.boundingRect())
            );
        }
    }
    const Document& document_;
    QString loaded_resource_;
    std::unique_ptr<QSvgRenderer> renderer_;
};
QString destinationPath(const QString& destination, const QString& project) {
    const QFileInfo target(destination);
    const auto parent_path = target.dir().canonicalPath();
    if (!target.isAbsolute() || parent_path.isEmpty()
        || target.suffix().compare("pdf", Qt::CaseInsensitive) || target.exists()
        || target.isSymLink())
        throw std::runtime_error("new local PDF required");
    QDir parent(parent_path);
    const auto project_path = QFileInfo(project).canonicalFilePath();
    do {
        if (parent.absolutePath() == project_path
            || parent.dirName().endsWith(".shape", Qt::CaseInsensitive)
            || parent.dirName().endsWith(".deck", Qt::CaseInsensitive))
            throw std::runtime_error("PDF destination inside project");
    } while (parent.cdUp());
    return QDir(parent_path).filePath(target.fileName());
}
} // namespace
std::shared_ptr<const Document> prepare(const QJsonObject& plan) {
    if (plan["schema"] != "shape.card-print-plan/1" || plan["units"] != "mm"
        || plan["line_cap"] != "butt")
        throw std::runtime_error("unknown print plan");
    const auto pages = plan["pages"].toArray();
    const auto imposition = plan["imposition"].toObject();
    const auto inferredSides = plan["duplex"].toBool() ? QStringLiteral("duplex")
                               : !pages.isEmpty() && pages.first().toObject()["side"] == "back"
                                   ? QStringLiteral("backs")
                                   : QStringLiteral("fronts");
    const auto sides =
        imposition["sides"].isUndefined() ? inferredSides : imposition["sides"].toString();
    if (sides != "fronts" && sides != "duplex" && sides != "backs")
        throw std::runtime_error("invalid print sides");
    const bool duplex = sides == "duplex";
    const bool hasBack = sides != "fronts";
    if (!plan["duplex"].isUndefined()
        && (!plan["duplex"].isBool() || plan["duplex"].toBool() != duplex))
        throw std::runtime_error("inconsistent duplex plan");
    const auto flip = imposition["flip_edge"].isUndefined() ? QStringLiteral("long")
                                                            : imposition["flip_edge"].toString();
    if (flip != "long" && flip != "short")
        throw std::runtime_error("invalid print flip edge");
    for (const auto* key : {"back_offset_x_mm", "back_offset_y_mm"}) {
        if (imposition[key].isUndefined())
            continue;
        const auto value = number(imposition, key);
        if (std::abs(value) > 10 || std::abs(value * 1000 - std::round(value * 1000)) > 0.000001)
            throw std::runtime_error("invalid back alignment");
    }
    const int expectedCopies = integer(plan, "total_copies", 1, 4096);
    const int expectedPages = integer(plan, "page_count", 1, duplex ? 512 : 256);
    const int expectedSheets = hasBack ? integer(plan, "sheet_count", 1, 256) : expectedPages;
    if (expectedPages != expectedSheets * (duplex ? 2 : 1) || pages.size() != expectedPages)
        throw std::runtime_error("inconsistent print sheet count");
    const int expectedPlacements =
        hasBack ? integer(plan, "total_placements", 1, 8192) : expectedCopies;
    if (expectedPlacements != expectedCopies * (duplex ? 2 : 1))
        throw std::runtime_error("inconsistent print placement count");
    auto result = std::make_shared<Document>();
    if (!imposition["back_bleed_mm"].isUndefined()) {
        const auto bleed = number(imposition, "back_bleed_mm");
        if (bleed < 0 || bleed > 3 || std::abs(bleed * 1000 - std::round(bleed * 1000)) > 0.000001)
            throw std::runtime_error("invalid back bleed");
        // Older plans omit the measurement; those retain their original painter behavior.
        if (hasBack)
            result->back_bleed_mm = bleed;
    }
    result->name = plan["name"].toString();
    result->sheet_mm = QSizeF(number(plan, "sheet_width_mm"), number(plan, "sheet_height_mm"));
    result->stroke_mm = number(plan["options"].toObject(), "stroke_width_mm");
    const auto cut_style = plan["options"].toObject()["cut_line_style"];
    if (!cut_style.isUndefined() && cut_style != "corner_marks" && cut_style != "dashed_grid")
        throw std::runtime_error("unknown cut-line style");
    result->dashed_cut_grid = cut_style == "dashed_grid";
    if (result->sheet_mm.width() < 100 || result->sheet_mm.width() > 1000
        || result->sheet_mm.height() < 100 || result->sheet_mm.height() > 1000
        || result->stroke_mm <= 0 || result->stroke_mm > 2)
        throw std::runtime_error("invalid print sheet");
    double gap = 0;
    if (result->back_bleed_mm > 0) {
        gap = number(plan["options"].toObject(), "gap_mm");
        if (gap < 0 || gap > 30)
            throw std::runtime_error("invalid back trim gap");
    }
    const double trimPadding = result->dashed_cut_grid ? gap / 2 : 0;
    qint64 bytes = 0;
    for (const auto& value : plan["cards"].toArray()) {
        const auto card = value.toObject();
        const auto id = card["id"].toString();
        const auto svg = card["svg"].toString().toUtf8();
        bytes += svg.size();
        if (id.isEmpty() || svg.isEmpty() || result->cards.contains(id)
            || bytes > 128 * 1024 * 1024)
            throw std::runtime_error("invalid print resource");
        result->cards.insert(id, svg);
    }
    if (result->cards.isEmpty() || result->cards.size() > (hasBack ? 65 : 64)
        || (sides == "backs" && result->cards.size() != 1)
        || (hasBack && !result->cards.contains(QStringLiteral("@deck/back"))))
        throw std::runtime_error("invalid card count");
    const QRectF sheet(QPointF(0, 0), result->sheet_mm);
    const auto bounds = sheet.adjusted(-0.001, -0.001, 0.001, 0.001);
    int placements = 0;
    using Copy = std::pair<QString, int>;
    std::map<Copy, int> fronts, backs;
    for (const auto& value : pages) {
        Page page;
        const auto input = value.toObject();
        if (number(input, "index") != result->pages.size())
            throw std::runtime_error("invalid print page order");
        const int index = result->pages.size();
        const auto expectedSide = sides == "backs" || (duplex && index % 2 == 1)
                                      ? QStringLiteral("back")
                                      : QStringLiteral("front");
        page.side = input["side"].isUndefined() && !hasBack ? QStringLiteral("front")
                                                            : input["side"].toString();
        page.sheet_index = input["sheet_index"].isUndefined() && !hasBack
                               ? index
                               : integer(input, "sheet_index", 0, 255);
        if (page.side != expectedSide || page.sheet_index != (duplex ? index / 2 : index))
            throw std::runtime_error("invalid print sheet side");
        for (const auto& placement : input["slots"].toArray()) {
            const auto item = placement.toObject();
            Slot slot;
            slot.card_id = item["card_id"].toString();
            slot.copy_index = integer(item, "copy_index", 1, 65535);
            slot.rect_mm = rect(item["rect_mm"].toObject());
            slot.content_rect_mm = rect(item["content_rect_mm"].toObject());
            slot.resource_id =
                item["resource_id"].isUndefined() ? slot.card_id : item["resource_id"].toString();
            slot.face = item["face"].isUndefined() && !hasBack ? QStringLiteral("front")
                                                               : item["face"].toString();
            if (slot.card_id.isEmpty() || !result->cards.contains(slot.resource_id)
                || slot.face != page.side
                || slot.resource_id
                       != (slot.face == "back" ? QStringLiteral("@deck/back") : slot.card_id)
                || !bounds.contains(slot.rect_mm)
                || !slot.rect_mm.adjusted(-0.001, -0.001, 0.001, 0.001)
                        .contains(slot.content_rect_mm))
                throw std::runtime_error("invalid card placement");
            readBackBleed(slot, item, sheet, trimPadding, result->back_bleed_mm);
            auto& copies = slot.face == "back" ? backs : fronts;
            if (!copies.emplace(Copy{slot.card_id, slot.copy_index}, page.sheet_index).second)
                throw std::runtime_error("duplicate print copy");
            page.placements.push_back(slot);
            if (++placements > expectedPlacements || page.placements.size() > 512)
                throw std::runtime_error("too many print copies");
        }
        if (page.side == "back" && result->back_bleed_mm > 0)
            validateBackInk(page, gap, trimPadding, result->back_bleed_mm);
        for (const auto& line : input["crop_marks"].toArray()) {
            const auto mark = line.toObject();
            QLineF segment(
                number(mark, "x1"),
                number(mark, "y1"),
                number(mark, "x2"),
                number(mark, "y2")
            );
            if (!bounds.contains(segment.p1()) || !bounds.contains(segment.p2()))
                throw std::runtime_error("invalid crop mark");
            page.crop_marks.push_back(segment);
            if (page.crop_marks.size() > page.placements.size() * 8)
                throw std::runtime_error("too many crop marks");
        }
        if (page.placements.isEmpty() || page.crop_marks.isEmpty())
            throw std::runtime_error("empty print page");
        result->pages.push_back(std::move(page));
        if (result->pages.size() > expectedPages)
            throw std::runtime_error("too many print pages");
    }
    if (result->pages.size() != expectedPages || placements != expectedPlacements
        || (sides != "backs" && fronts.size() != size_t(expectedCopies))
        || (hasBack && backs.size() != size_t(expectedCopies)) || (duplex && fronts != backs))
        throw std::runtime_error("incomplete print plan");
    if (result->back_bleed_mm > 0) {
        const auto resource = QStringLiteral("@deck/back");
        const auto original = result->cards.value(resource);
        auto normalized = normalizedBackSvg(original);
        if (bytes - original.size() + normalized.size() > 128 * 1024 * 1024)
            throw std::runtime_error("normalized shared back exceeds print resource budget");
        result->cards[resource] = std::move(normalized);
    }
    for (const auto* key :
         {"name",
          "source",
          "options",
          "imposition",
          "sheet_width_mm",
          "sheet_height_mm",
          "columns",
          "rows",
          "slots_per_page",
          "total_copies",
          "page_count"})
        result->summary[key] = plan[key];
    result->summary["total_placements"] = placements;
    result->summary["sheet_count"] = expectedSheets;
    return result;
}
QImage preview(const Document& document, int index) {
    const double scale = 1200. / std::max(document.sheet_mm.width(), document.sheet_mm.height());
    QImage image(
        QSize(
            int(std::ceil(document.sheet_mm.width() * scale)),
            int(std::ceil(document.sheet_mm.height() * scale))
        ),
        QImage::Format_RGB32
    );
    if (image.isNull())
        throw std::runtime_error("print preview allocation failed");
    // Fractional paper dimensions can leave partially painted pixels at the rounded raster edge.
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.scale(scale, scale);
    SheetPainter(document).paint(painter, index, true);
    return image;
}
void exportPdf(const Document& document, const QString& destination, const QString& project) {
    const auto path = destinationPath(destination, project);
    QTemporaryFile temporary(QFileInfo(path).dir().filePath(".deck-cards-XXXXXX.pdf"));
    if (!temporary.open())
        throw std::runtime_error("cannot create PDF temporary file");
    const auto temporary_path = temporary.fileName();
    temporary.close();
    {
        QPdfWriter writer(temporary_path);
        writer.setResolution(300);
        writer.setPageSize(
            QPageSize(document.sheet_mm, QPageSize::Millimeter, QString(), QPageSize::ExactMatch)
        );
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));
        writer.setTitle(document.name);
        writer.setCreator(QStringLiteral("Deck"));
        QPainter painter(&writer);
        if (!painter.isActive())
            throw std::runtime_error("PDF writer unavailable");
        SheetPainter sheets(document);
        for (int page = 0; page < document.pages.size(); ++page) {
            if (page && !writer.newPage())
                throw std::runtime_error("PDF page unavailable");
            const QPainterStateGuard state(&painter);
            painter.scale(writer.resolution() / 25.4, writer.resolution() / 25.4);
            sheets.paint(painter, page, false);
        }
        if (!painter.end())
            throw std::runtime_error("PDF finalization failed");
    }
    if (QFileInfo(temporary_path).size() == 0)
        throw std::runtime_error("empty PDF");
    std::error_code error;
    std::filesystem::create_hard_link(temporary_path.toStdString(), path.toStdString(), error);
    if (error)
        throw std::runtime_error(error.message());
}
} // namespace card_print
