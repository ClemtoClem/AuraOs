#include "shell/lang/ast.hpp"

namespace aura::shell::lang {

NodeId NodeArena::Allocate(NodeKind kind, std::uint16_t line) {
    if (m_count >= CAPACITY) {
        return INVALID_NODE;
    }
    Node& node = m_nodes[m_count];
    node = Node{};
    node.kind = kind;
    node.line = line;
    return m_count++;
}

Node& NodeArena::At(NodeId id) {
    return m_nodes[id];
}

const Node& NodeArena::At(NodeId id) const {
    return m_nodes[id];
}

} /* namespace aura::shell::lang */
