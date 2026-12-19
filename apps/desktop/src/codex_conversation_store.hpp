//! Local Codex conversation history keyed by an exact Deck document identity.
#pragma once
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class CodexConversationStore final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by Deck")

  public:
    explicit CodexConversationStore(const QString& settings, QObject* parent = nullptr);
    Q_INVOKABLE QVariantMap load(const QString& documentKey) const;
    Q_INVOKABLE QVariantMap save(
        const QString& documentKey,
        const QString& expectedRevision,
        const QVariantMap& state
    ) const;

  private:
    QString directory_;
};
