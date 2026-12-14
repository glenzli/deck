#include "card_layout_preview.hpp"

#include <QXmlStreamReader>
#include <QXmlStreamWriter>

QString CardLayoutPreview::source(
    const QString& svg,
    bool sharedFrame,
    const QStringList& templateTextSlots
) const {
    if (svg.isEmpty())
        return {};

    QXmlStreamReader reader(svg);
    QString result;
    result.reserve(svg.size() + 256);
    QXmlStreamWriter writer(&result);
    int depth = 0;
    QList<int> fadedGroups;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isDTD() || reader.isEntityReference())
            return {};
        if (reader.isStartElement()) {
            if (depth == 0 && reader.name() != u"svg")
                return {};
            ++depth;
            const auto attributes = reader.attributes();
            const bool raster = reader.name() == u"image";
            const bool cardText =
                reader.name() == u"text"
                && (!sharedFrame || templateTextSlots.contains(attributes.value(u"id")));
            const bool wrap = cardText || (raster && attributes.hasAttribute(u"opacity"));
            if (wrap) {
                writer.writeStartElement(u"g");
                writer.writeAttribute(u"opacity", raster ? u"0.28" : u"0.42");
                fadedGroups.append(depth);
            }
            writer.writeCurrentToken(reader);
            if (raster && !wrap) {
                // Put opacity on the image itself so a block can reuse it through <use>.
                writer.writeAttribute(u"opacity", u"0.28");
            }
        } else if (reader.isEndElement()) {
            writer.writeCurrentToken(reader);
            if (!fadedGroups.isEmpty() && fadedGroups.back() == depth) {
                fadedGroups.removeLast();
                writer.writeEndElement();
            }
            --depth;
        } else {
            writer.writeCurrentToken(reader);
        }
    }
    if (reader.hasError() || writer.hasError())
        return {};
    return "data:image/svg+xml;base64," + QString::fromLatin1(result.toUtf8().toBase64());
}
