// The chosen item, all of it: its text or picture, where and when it came from, and what can be done with it.
#pragma once
#include <QWidget>

#include "entry.h"

class History;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;

class DetailPanel : public QWidget {
    Q_OBJECT
public:
    explicit DetailPanel(History* history, QWidget* parent = nullptr);
    void showEntry(const EntryPtr& e);  // nothing: the panel says so
    EntryPtr entry() const { return e_; }
    void refresh() { showEntry(e_); }
    void applyKeys();  // the tooltips say the keys as they are now

signals:
    void copyRequested(bool plain);
    void pinRequested();
    void deleteRequested();
    void editRequested();
    void tagsRequested();
    void textRequested();  // the text in a picture
    void hideRequested();

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void showPicture();
    void fitActions();  // the second copy button's words, when there's room for them
    History* history_;
    EntryPtr e_;
    bool shown_ = false;  // a hidden item shown for now
    QLabel *title_, *picture_, *swatch_, *secretText_, *colorValues_;
    QPlainTextEdit* text_;
    QStackedWidget* stack_;
    QWidget *body_, *nothing_, *meta_, *actions_;
    QList<QLabel*> metaKeys_, metaValues_;
    QPushButton *copy_, *plain_, *show_, *notSecret_, *ocr_;
    QToolButton *pin_, *delete_, *edit_, *tags_, *close_;
    QByteArray png_;
};
