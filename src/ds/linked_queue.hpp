#pragma once

#include <cstddef>
#include <utility>

namespace ds {

/**
 * @brief Custom singly-linked FIFO queue implementation built from scratch over linked nodes.
 *        Replaces std::queue in ConcurrentQueue (REQ-FR-05).
 */
template <typename T>
class LinkedQueue {
private:
    struct Node {
        T value;
        Node* next = nullptr;

        explicit Node(const T& v) : value(v) {}
        explicit Node(T&& v) : value(std::move(v)) {}
    };

    Node* head_ = nullptr;
    Node* tail_ = nullptr;
    size_t size_ = 0;

public:
    LinkedQueue() = default;

    ~LinkedQueue() {
        clear();
    }

    LinkedQueue(const LinkedQueue&) = delete;
    LinkedQueue& operator=(const LinkedQueue&) = delete;

    LinkedQueue(LinkedQueue&& other) noexcept
        : head_(other.head_), tail_(other.tail_), size_(other.size_) {
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
    }

    LinkedQueue& operator=(LinkedQueue&& other) noexcept {
        if (this == &other) return *this;
        clear();
        head_ = other.head_;
        tail_ = other.tail_;
        size_ = other.size_;
        other.head_ = nullptr;
        other.tail_ = nullptr;
        other.size_ = 0;
        return *this;
    }

    void push(const T& item) {
        Node* node = new Node(item);
        if (!tail_) {
            head_ = tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
    }

    void push(T&& item) {
        Node* node = new Node(std::move(item));
        if (!tail_) {
            head_ = tail_ = node;
        } else {
            tail_->next = node;
            tail_ = node;
        }
        ++size_;
    }

    bool pop(T& out) {
        if (!head_) return false;
        Node* oldHead = head_;
        out = std::move(oldHead->value);
        head_ = oldHead->next;
        if (!head_) {
            tail_ = nullptr;
        }
        delete oldHead;
        --size_;
        return true;
    }

    void clear() {
        while (head_) {
            Node* next = head_->next;
            delete head_;
            head_ = next;
        }
        tail_ = nullptr;
        size_ = 0;
    }

    bool empty() const noexcept { return size_ == 0; }
    size_t size() const noexcept { return size_; }
};

} // namespace ds
