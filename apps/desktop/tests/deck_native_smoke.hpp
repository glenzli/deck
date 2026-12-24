#pragma once
#include <QObject>
#include <QString>
#include <QUrl>
class DesktopBackend;
class CardKitController;
class CardPrintController;
class DeckDocumentController;
class UiPreferences;
namespace deck_native_smoke {
class PdfOpenProbe final : public QObject {
    Q_OBJECT
  public:
    QUrl opened;
    Q_INVOKABLE void open(const QUrl& url) {
        opened = url;
    }
};
bool verify(
    QObject&,
    DesktopBackend&,
    CardKitController&,
    CardPrintController&,
    DeckDocumentController&,
    UiPreferences&,
    const QString& evidence
);
} // namespace deck_native_smoke
