// Writing on the picture: a small dialog, and the text drawn into an image that becomes its own layer.
#pragma once
#include <QColor>
#include <QDialog>
#include <QFont>
#include <QImage>

class QFontComboBox;
class QPlainTextEdit;
class QSpinBox;
class QToolButton;
class QLabel;

namespace wp {
struct TextSpec {
    QString text;
    QFont font;      // size in pixels of the picture
    QColor colour;
};
int textPadding(const TextSpec& t);
QImage renderText(const TextSpec& t);   // null if there is nothing to draw or it would be absurdly large

class TextDialog : public QDialog {
public:
    TextDialog(const QColor& colour, int defaultSize, QWidget* parent);
    TextSpec spec() const;
    void done(int result) override;
private:
    void preview();
    QPlainTextEdit* m_text;
    QFontComboBox* m_family;
    QSpinBox* m_size;
    QToolButton *m_bold, *m_italic, *m_colourButton;
    QLabel* m_preview;
    QColor m_colour;
};
} // namespace wp
