#pragma once

#include <memory>
#include <string>
#include <vector>
#include <sys/types.h>

struct Node {
    int id;
    pid_t pid;
    std::string endpoint;
    std::unique_ptr<Node> left;
    std::unique_ptr<Node> right;
};

class Tree {
public:
    Node* root() const { return root_.get(); }
    Node* find(int id) const;
    std::vector<int> route(int id) const;
    Node* insertion_parent() const;
    Node* replacement() const;
    void insert(int id, pid_t pid, const std::string& endpoint);
    std::unique_ptr<Node> detach(int id);
    void remove(int id);

private:
    std::unique_ptr<Node> root_;
    std::unique_ptr<Node>* slot(int id);
};

std::size_t size(const Node* node);
