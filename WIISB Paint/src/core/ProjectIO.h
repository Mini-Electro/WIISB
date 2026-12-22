// .wpaint project container (see docs/FORMAT.md) and image import/export.
#pragma once
#include "Document.h"
#include <QByteArray>
#include <QString>
#include <memory>

namespace wp {
constexpr int kProjectVersion = 2;   // 1 = stills, 2 = animated (ANIM + FPLN chunks)
constexpr int kMaxDimension = 16384;
constexpr qint64 kMaxPixels = 100'000'000;

struct IOResult {
    bool ok = false;
    QString error;
    static IOResult success() { return {true, {}}; }
    static IOResult fail(const QString& e) { return {false, e}; }
};
struct SaveOptions {
    qint64 failAfterBytes = -1; // test hook: abort the write after N bytes to simulate a full disk / yanked drive
};

QByteArray serializeProject(const Document& doc);
std::unique_ptr<Document> parseProject(const QByteArray& data, QString* error);
IOResult saveProject(const Document& doc, const QString& path, const SaveOptions& opt = {});
IOResult saveBytesAtomic(const QByteArray& data, const QString& path, const SaveOptions& opt = {});
std::unique_ptr<Document> loadProject(const QString& path, QString* error);
QImage readProjectThumbnail(const QString& path);

// Flatten helpers / export
QImage compositeStraight(const Document& doc);                       // transparent, straight alpha
QImage flattenOver(const Document& doc, const QColor& matte);       // opaque, over matte
IOResult exportPng(const Document& doc, const QString& path);
IOResult exportJpeg(const Document& doc, const QString& path, const QColor& matte, int quality);
QImage previewJpeg(const Document& doc, const QColor& matte, int quality); // what the file would look like
std::unique_ptr<Document> importImage(const QString& path, QString* error);
quint32 crc32(const char* d, qsizetype n);
} // namespace wp
