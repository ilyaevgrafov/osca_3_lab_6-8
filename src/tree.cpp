#include "tree.hpp"

std::size_t size(const Node* node) {
    if (!node) return 0;
    return 1 + size(node->left.get()) + size(node->right.get());
}

namespace {

Node* find_node(Node* node, int id) {
    if (!node || node->id == id) return node;
    Node* found = find_node(node->left.get(), id);
    return found ? found : find_node(node->right.get(), id);
}

std::unique_ptr<Node>* find_slot(std::unique_ptr<Node>& node, int id) {
    if (!node) return nullptr;
    if (node->id == id) return &node;
    auto* found = find_slot(node->left, id);
    return found ? found : find_slot(node->right, id);
}

bool find_route(const Node* node, int id, std::vector<int>& path) {
    if (!node) return false;
    path.push_back(node->id);
    if (node->id == id || find_route(node->left.get(), id, path) ||
        find_route(node->right.get(), id, path)) {
        return true;
    }
    path.pop_back();
    return false;
}

}

Node* Tree::find(int id) const {
    return find_node(root(), id);
}

std::unique_ptr<Node>* Tree::slot(int id) {
    return find_slot(root_, id);
}

std::vector<int> Tree::route(int id) const {
    std::vector<int> path;
    find_route(root(), id, path);
    return path;
}

Node* Tree::insertion_parent() const {
    Node* node = root();
    while (node) {
        Node* next = size(node->left.get()) <= size(node->right.get())
                         ? node->left.get() : node->right.get();
        if (!next) return node;
        node = next;
    }
    return nullptr;
}

Node* Tree::replacement() const {
    Node* node = root();
    while (node && (node->left || node->right)) {
        node = size(node->left.get()) > size(node->right.get())
                   ? node->left.get() : node->right.get();
    }
    return node;
}

void Tree::insert(int id, pid_t pid, const std::string& endpoint) {
    Node* parent = insertion_parent();
    auto node = std::make_unique<Node>(Node{id, pid, endpoint, nullptr, nullptr});
    if (!parent) root_ = std::move(node);
    else if (!parent->left) parent->left = std::move(node);
    else parent->right = std::move(node);
}

std::unique_ptr<Node> Tree::detach(int id) {
    auto* owner = slot(id);
    return owner ? std::move(*owner) : nullptr;
}

void Tree::remove(int id) {
    Node* leaf = replacement();
    if (!leaf || !find(id)) return;
    auto moved = detach(leaf->id);
    if (moved->id == id) return;

    auto* owner = slot(id);
    moved->left = std::move((*owner)->left);
    moved->right = std::move((*owner)->right);
    *owner = std::move(moved);
}
