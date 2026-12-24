#pragma once

#include <qevent.h>

// Modified from https://stackoverflow.com/a/78987444
// Posted by CPPUIX, modified by community. See post 'Timeline' for change history
// Retrieved 2026-12-20, License - CC BY-SA 4.0
// This reworked version of the suggested solution creates the least quirky TAB
// behavior I managed to achieve. It involves an extra TAB keystroke which closes
// the persistent editor before it allows the focus to move to the next widget.
template<class T>
class Escapable : public T
{
public:
    using T::T;

protected:
    QModelIndex moveCursor(T::CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override
    {
        struct ParentWidget : public QWidget
        {
            using QWidget::focusNextChild;
            using QWidget::focusPreviousChild;
        };
        QModelIndex current = T::currentIndex();
        ParentWidget* const parent = static_cast<ParentWidget*>(T::parentWidget());
        if (cursorAction == T::MoveNext && current.row() == T::model()->rowCount() - 1 && current.column() == T::model()->columnCount() - 1)
        {
            if (T::isPersistentEditorOpen(T::model()->index(current.row(), current.column())))
                parent->focusNextChild();
        }
        else if (cursorAction == T::MovePrevious && current.row() == 0 && current.column() == 0)
        {
            if (T::isPersistentEditorOpen(T::model()->index(current.row(), current.column())))
                parent->focusPreviousChild();
        }
        else
        {
            current = T::moveCursor(cursorAction, modifiers);
        }
        return current;
    }
    void focusInEvent(QFocusEvent *event) override
    {
        T::focusInEvent(event);
        QModelIndex current;
        switch (event->reason())
        {
        case Qt::TabFocusReason:
            current = T::model()->index(0, 0);
            break;
        case Qt::BacktabFocusReason:
            current = T::model()->index(T::model()->rowCount() - 1, T::model()->columnCount() - 1);
            break;
        default:
            break;
        }
        if (current.isValid())
        {
            T::setCurrentIndex(current);
            if (T::editTriggers() & T::CurrentChanged)
                T::edit(current);
        }
    }
};
