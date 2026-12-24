#pragma once

// One edit of a value: shown as it changes, then kept as one undoable step or put back.
template <typename T>
struct IValueEditTransaction
{
    virtual void Preview(const T& value) = 0;
    virtual void Commit(const T& value) = 0;
    virtual void Cancel() = 0;
    virtual ~IValueEditTransaction() = default;
};
