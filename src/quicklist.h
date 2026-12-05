// The quick list: the nine newest things copied, in a small menu at the text cursor of any app. A number key pastes
// one there at once, and Shift with it as plain text; ↑ ↓ and Enter, or a click, work too. Tab shows the pinned items
// instead. Typing a letter turns it into a search of the whole history, in the same place: then the numbers are
// typed, and the first nine are chosen with the keys held for them in the window (Ctrl+1…9). Esc goes back from the
// search, and then closes it; so does a click anywhere else. Space shows the whole of the chosen item beside it.
// Nothing runs while it's closed.
#pragma once
#include <QRect>
#include <QTimer>
#include <QWidget>

#include "entry.h"

class FloatingPanel;
class History;
class HistoryModel;
class QLabel;
class QListView;
class QuickPreview;
class QStackedWidget;
class QToolButton;
class SearchField;

class QuickList : public QWidget {
    Q_OBJECT
public:
    static constexpr int ROWS = 9, ROW = 30, WIDTH = 344;
    explicit QuickList(History* history, QWidget* parent = nullptr);
    // under the text cursor (or above it, where there's no room under it); at the mouse pointer when it's empty
    void popUp(const QRect& caret);
    void dismiss();
    void applyKeys();  // after they were changed in Settings
    bool showsPinned() const { return pinned_; }
    void showPinned(bool on);
    bool searching() const { return searching_; }
    void startSearch(const QString& typed = {});  // the search in place of the tabs, with what was typed in it
    void stopSearch();                            // and back to the newest (or the pinned items)
    int rows() const;  // shown now: up to nine
    EntryPtr at(int row) const;
    // the whole of the chosen item, in a window of its own beside the list; Space turns it on and off, and it stays
    // as it was the next time (settings: quickPreview). It never takes the focus
    bool previewing() const;
    void setPreview(bool on);
    QWidget* previewWindow() const;  // for the pictures of the screens

signals:
    void chosen(const EntryPtr& e, bool plain);
    void dismissed();  // closed without choosing

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void changeEvent(QEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    void choose(int row, bool plain);
    void select(int row);
    void fit();  // the size for the rows there are, at the same place
    void searchNow();
    void updatePreview();  // for the row chosen now
    void placePreview();   // beside the list: on its right, or on its left where the screen ends
    History* history_;
    QuickPreview* preview_;
    HistoryModel* model_;
    FloatingPanel* panel_;
    QStackedWidget* top_;  // the tabs, or the search
    QWidget* tabs_;
    QToolButton *newest_, *pins_, *find_;
    SearchField* search_;
    QListView* list_;
    QLabel *empty_, *hint_;
    QRect caret_;
    QPoint pointer_;  // where the mouse pointer was when it opened: a row is chosen with it only once it moves
    bool pinned_ = false, searching_ = false, choosing_ = false, moved_ = false;
    int hit_ = -1;        // the row chosen: in the accent colour while the menu goes
    QTimer searchLater_;  // in a very long history, letters typed quickly are searched for together
    friend class QuickRow;
};
