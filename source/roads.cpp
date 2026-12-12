#include "roads.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

bool Roads::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/city/roads.bin", "rb"), std::fclose);
    struct Header { char magic[4]; u16 points, links; };
    struct Link { Id to; u16 width; };
    static_assert(sizeof(Node) == 12 && sizeof(Link) == 4 && sizeof(Header) == 8);
    Header header{};
    if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
        std::memcmp(header.magic, "MRD1", 4) || header.points < 2 || header.points > 4096 ||
        !header.links || header.links > 8192) return false;
    nodes.resize(header.points);
    std::vector<Link> packed(header.links);
    if (std::fread(nodes.data(), sizeof(Node), nodes.size(), file.get()) != nodes.size() ||
        std::fread(packed.data(), sizeof(Link), packed.size(), file.get()) != packed.size() ||
        std::fgetc(file.get()) != EOF || nodes.front().first) return false;
    lanes.reserve(packed.size());
    for (unsigned i = 0; i < nodes.size(); ++i) {
        const auto& a = nodes[i];
        const unsigned last = i + 1 < nodes.size() ? nodes[i + 1].first : packed.size();
        if (a.first > last || last > packed.size() || std::abs(float(a.x)) > 300000 ||
            std::abs(float(a.y)) > 300000) return false;
        for (unsigned j = a.first; j < last; ++j) {
            const auto link = packed[j];
            if (link.to >= nodes.size() || link.width < 100 || link.width > 300) return false;
            const auto& b = nodes[link.to];
            const float x = float(b.x) - a.x, y = float(b.y) - a.y;
            const float length = std::hypot(x, y);
            if (length < 75 || length > 4200) return false;
            lanes.push_back({Id(i), link.to, link.width, length, x / length, y / length, std::atan2(x, y)});
        }
    }
    best.resize(lanes.size());
    parent.resize(lanes.size());
    queue.reserve(384);
    return true;
}

StreetPosition Roads::point(Id id, float metres, float extraSide) const {
    const auto& edge = lanes[id];
    const auto& a = nodes[edge.from];
    const auto& b = nodes[edge.to];
    const float side = edge.width + extraSide;
    const float height = a.z + (b.z - a.z) * std::clamp(metres / edge.length, 0.0f, 1.0f);
    return {a.x + edge.dx * metres + edge.dy * side, a.y + edge.dy * metres - edge.dx * side, height, edge.yaw};
}

float Roads::along(Id id, const StreetPosition& p) const {
    const auto& edge = lanes[id];
    const auto& a = nodes[edge.from];
    return (p.x - a.x) * edge.dx + (p.y - a.y) * edge.dy;
}

float Roads::lateral(Id id, const StreetPosition& p) const {
    const auto& edge = lanes[id];
    const auto& a = nodes[edge.from];
    return (p.x - a.x) * edge.dy - (p.y - a.y) * edge.dx - edge.width;
}

Roads::Match Roads::nearest(const StreetPosition& p, float radius, bool preferHeading) const {
    Match found;
    float bestScore = radius * radius;
    const float sx = preferHeading ? std::sin(p.yaw) : 0, sy = preferHeading ? std::cos(p.yaw) : 0;
    for (unsigned i = 0; i < lanes.size(); ++i) {
        const auto& edge = lanes[i];
        const auto& a = nodes[edge.from];
        const auto& b = nodes[edge.to];
        const float margin = radius + edge.width;
        if (p.x < std::min(a.x, b.x) - margin || p.x > std::max(a.x, b.x) + margin ||
            p.y < std::min(a.y, b.y) - margin || p.y > std::max(a.y, b.y) + margin) continue;
        const float length = std::clamp(along(i, p), 0.0f, edge.length);
        const auto q = point(i, length);
        if (std::abs(p.height - q.height) > 200) continue;
        const float opposite = preferHeading ? 1 - (sx * edge.dx + sy * edge.dy) : 0;
        const float score = streetDistanceSquared(p, q) + 44000 * opposite;
        if (score >= bestScore) continue;
        bestScore = score;
        found = {Id(i), length};
    }
    return found;
}

Roads::Id Roads::next(Id incoming, unsigned variation) const {
    const auto& in = lanes[incoming];
    Id bestLane = kNone;
    float bestScore = -2;
    for (unsigned i = nodes[in.to].first; i < end(in.to); ++i) {
        const auto& out = lanes[i];
        const float direction = in.dx * out.dx + in.dy * out.dy;
        if (out.to == in.from || direction < -.76f) continue;
        const unsigned salt = variation * 37 + i * 79 + (variation ^ i) * 29;
        const float score = direction * .26f + (salt % 103) / 103.0f;
        if (score <= bestScore) continue;
        bestScore = score;
        bestLane = i;
    }
    return bestLane;
}

Roads::Id Roads::junctionAtEnd(Id incoming) const {
    const Id to = lanes[incoming].to;
    return end(to) - nodes[to].first >= 3 ? to : kNone;
}

float Roads::junctionDistanceSquared(Id junction, const StreetPosition& p) const {
    const auto& node = nodes[junction];
    return streetDistanceSquared(p, {float(node.x), float(node.y)});
}

Roads::Id Roads::reverseOf(Id id) const {
    const auto& edge = lanes[id];
    for (unsigned i = nodes[edge.to].first; i < end(edge.to); ++i) {
        if (lanes[i].to == edge.from) return i;
    }
    return kNone;
}

bool Roads::reached(Id incoming, Id outgoing, const StreetPosition& p) const {
    const auto& edge = lanes[incoming];
    if (along(incoming, p) >= edge.length - 65) return true;
    if (outgoing == kNone || along(outgoing, p) < 45) return false;
    const auto& joint = nodes[edge.to];
    return streetDistanceSquared(p, {float(joint.x), float(joint.y)}) < 425 * 425;
}

StreetPosition Roads::aim(Id incoming, Id outgoing, const StreetPosition& p, float ahead) const {
    const auto& edge = lanes[incoming];
    const float goal = std::max(0.0f, along(incoming, p) + ahead);
    if (outgoing == kNone || goal < edge.length) {
        const float endOfLane = outgoing == kNone ? edge.length - 85 : edge.length;
        return point(incoming, std::max(0.0f, std::min(goal, endOfLane)));
    }
    return point(outgoing, std::min(goal - edge.length, lanes[outgoing].length));
}

bool Roads::route(Id start, Id target, Id avoid, Route& out) {
    out.count = 0;
    if (start == kNone || target == kNone || start == target) return false;
    const auto& goal = nodes[lanes[target].to];
    const auto heuristic = [&](Id id) {
        const auto& at = nodes[lanes[id].to];
        const float dx = std::abs(float(at.x - goal.x)), dy = std::abs(float(at.y - goal.y));
        return std::max(dx, dy) + .38f * std::min(dx, dy);
    };
    const auto later = [](const QueueEntry& a, const QueueEntry& b) { return a.estimate > b.estimate; };
    std::fill(best.begin(), best.end(), std::numeric_limits<float>::max());
    queue.clear();
    best[start] = 0;
    parent[start] = kNone;
    queue.push_back({heuristic(start), start});
    unsigned expanded = 0;
    while (!queue.empty() && expanded < 320) {
        std::pop_heap(queue.begin(), queue.end(), later);
        const auto current = queue.back();
        queue.pop_back();
        if (current.estimate > best[current.id] + heuristic(current.id) + 1) continue;
        if (current.id == target) {
            std::array<Id, 96> reverse;
            unsigned count = 0;
            for (Id id = target; id != kNone && count < reverse.size(); id = parent[id]) reverse[count++] = id;
            if (reverse[count - 1] != start) return false;
            out.count = std::min(count - 1, unsigned(out.lanes.size()));
            for (unsigned i = 0; i < out.count; ++i) out.lanes[i] = reverse[count - i - 2];
            return out.count != 0;
        }
        ++expanded;
        const auto& edge = lanes[current.id];
        for (unsigned id = nodes[edge.to].first; id < end(edge.to); ++id) {
            const auto& link = lanes[id];
            const float direction = edge.dx * link.dx + edge.dy * link.dy;
            if (id == avoid || link.to == edge.from || direction < -.76f) continue;
            const float price = best[current.id] + link.length + 160 * (1 - direction);
            if (price >= best[id]) continue;
            best[id] = price;
            parent[id] = current.id;
            queue.push_back({price + heuristic(id), Id(id)});
            std::push_heap(queue.begin(), queue.end(), later);
        }
    }
    return false;
}
