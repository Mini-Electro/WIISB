#include "ui/TextTool.h"
#include "ui/AppState.h"
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace wp {
int textPadding(const TextSpec& t) { return std::max(2, t.font.pixelSize() / 4); }

QImage renderText(const TextSpec& t) {
    if (t.text.trimmed().isEmpty()) return {};
    const QFontMetrics fm(t.font);
    const QRect box = fm.boundingRect(QRect(0, 0, 100000, 100000), Qt::AlignLeft | Qt::AlignTop | Qt::TextExpandTabs, t.text);
    const int pad = textPadding(t);
    const qint64 w = box.width() + 2 * pad, h = box.height() + 2 * pad;
    if (w <= 0 || h <= 0 || w * h > 60'000'000) return {};
    QImage img(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.setFont(t.font);
    p.setPen(t.colour);
    p.drawText(QRect(pad, pad, box.width() + pad, box.height() + pad), Qt::AlignLeft | Qt::AlignTop | Qt::TextExpandTabs, t.text);
    p.end();
    return img.convertToFormat(QImage::Format_ARGB32);
}

TextDialog::TextDialog(const QColor& colour, int defaultSize, QWidget* parent) : QDialog(parent), m_colour(colour) {
    setWindowTitle("Insert text");
    QSettings& st = AppState::I().settings();
    auto* v = new QVBoxLayout(this);
    m_text = new QPlainTextEdit;
    m_text->setPlaceholderText("Type here");
    m_text->setFixedHeight(100);
    v->addWidget(m_text);
    auto* h = new QHBoxLayout;
    m_family = new QFontComboBox;
    m_family->setCurrentFont(QFont(st.value("text/family", "Segoe UI").toString()));
    m_size = new QSpinBox;
    m_size->setRange(6, 2000);
    m_size->setSuffix(" px");
    m_size->setValue(st.value("text/size", defaultSize).toInt());
    auto toggle = [&](const QString& label, const QString& tip, const char* key) {
        auto* b = new QToolButton;
        b->setText(label);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setChecked(st.value(key, false).toBool());
        connect(b, &QToolButton::toggled, this, [this] { preview(); });
        return b;
    };
    m_bold = toggle("B", "Bold", "text/bold");
    m_italic = toggle("I", "Italic", "text/italic");
    m_colourButton = new QToolButton;
    m_colourButton->setToolTip("Text colour");
    m_colourButton->setFixedWidth(44);
    h->addWidget(m_family, 1);
    h->addWidget(m_size);
    h->addWidget(m_bold);
    h->addWidget(m_italic);
    h->addWidget(m_colourButton);
    v->addLayout(h);
    m_preview = new QLabel;
    m_preview->setFixedSize(460, 140);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setStyleSheet("background: #e9e9ee; border-radius: 6px;");
    v->addWidget(m_preview);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Add text");
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] { preview(); });
    connect(m_family, &QFontComboBox::currentFontChanged, this, [this] { preview(); });
    connect(m_size, QOverload<int>::of(&QSpinBox::valueChanged), this, [this] { preview(); });
    connect(m_colourButton, &QToolButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(m_colour, this, "Text colour");
        if (c.isValid()) { m_colour = c; preview(); }
    });
    preview();
    m_text->setFocus();
}

TextSpec TextDialog::spec() const {
    TextSpec t;
    t.text = m_text->toPlainText();
    t.font = QFont(m_family->currentFont().family());
    t.font.setPixelSize(m_size->value());
    t.font.setBold(m_bold->isChecked());
    t.font.setItalic(m_italic->isChecked());
    t.colour = m_colour;
    return t;
}

void TextDialog::preview() {
    m_colourButton->setStyleSheet(QString("background: %1;").arg(m_colour.name()));
    TextSpec t = spec();
    if (t.text.trimmed().isEmpty()) t.text = "Preview";
    t.font.setPixelSize(std::min(t.font.pixelSize(), 72));   // the preview box is small; the picture gets the real size
    const QImage img = renderText(t);
    QPixmap pm = QPixmap::fromImage(img);
    if (pm.width() > m_preview->width() || pm.height() > m_preview->height())
        pm = pm.scaled(m_preview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_preview->setPixmap(pm);
}

void TextDialog::done(int result) {
    if (result == QDialog::Accepted) {
        QSettings& st = AppState::I().settings();
        st.setValue("text/family", m_family->currentFont().family());
        st.setValue("text/size", m_size->value());
        st.setValue("text/bold", m_bold->isChecked());
        st.setValue("text/italic", m_italic->isChecked());
    }
    QDialog::done(result);
}
} // namespace wp
