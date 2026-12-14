#pragma once

#include <QJsonObject>
#include <QString>

class QObject;
class DesktopBackend;
class CardKitController;
class DeckDocumentController;

namespace card_chat_workflow_smoke {
QJsonObject verify(
    QObject&,
    DesktopBackend&,
    CardKitController&,
    DeckDocumentController&,
    const QString& directory,
    const QString& codexFixtureExecutable
);
}
