// What breaks in a server's match, on the computer of somebody who has joined it. The server says what gives way
// (RenderFrameData::breaks) and which pieces of the level are gone (piece_masks). Everything that comes of it is worked out here once
// more: debris that flies and lies about, trees that fall, dust and noise, what smokes and burns. Only whom it hurts is the server's
// business. Part of war_simulation.cpp.

void WarSimulation::Impl::tc_follow_breaks(RenderFrameData& f, float dt) {
    if (!rules_ || destruction_.Empty() || f.piece_mode_bit == 0u) return;
    dt = clamp_val(dt, 0.0f, 0.1f);
    FollowedBreaks& now = followed_breaks_;
    if (now.round != f.round || now.version != destruction_.Version()) { // another round, or a match of our own has been here
        now = {};
        now.round = f.round;
        loose_debris_.Clear();
        falling_trees_.Clear();
        destruction_.Reset();
        destruction_.bursts.clear();
    }
    if (collider_.GameModeBit() != f.piece_mode_bit) tc_show_mode(f.piece_mode_bit);

    for (const TcBreak& b : f.breaks) destruction_.Repeat(b);
    tc_let_fall();
    f.fx_events.insert(f.fx_events.end(), destruction_.effects.begin(), destruction_.effects.end());
    f.named_sounds.insert(f.named_sounds.end(), destruction_.sounds.begin(), destruction_.sounds.end());
    destruction_.ClearEvents();
    destruction_.bursts.clear();

    // Whatever broke before they came, or of which they have never heard. That something is gone may be known a little before how
    // it went, so this waits for a moment.
    if ((now.due -= dt) <= 0.0f) {
        now.due = 0.4f;
        std::vector<PieceMaskState> other;
        for (const PieceMaskState& m : f.piece_masks) if (!destruction_.Agrees(m)) other.push_back(m);
        for (const PieceMaskState& m : other) {
            const bool still = std::any_of(now.other.begin(), now.other.end(), [&](const PieceMaskState& o) { return o.placement_idx == m.placement_idx && o.hidden == m.hidden && o.state == m.state; });
            if (still || now.fresh) destruction_.Follow(m);
        }
        now.other = std::move(other);
        now.fresh = f.piece_masks.empty();
        destruction_.ClearEvents();
    }
    now.version = destruction_.Version();

    loose_debris_.eyes.assign(1u, f.camera_pos);
    loose_debris_.Step(dt, shots_, collider_, pool_.get());
    std::vector<FallingTrees::Leaves> leaves; // hide only from bots
    loose_debris_.TakeBursts(f.fx_events, [](int32_t, const DebrisSystem::Piece&) {});
    falling_trees_.Step(dt, f.fx_events, leaves);
    loose_debris_.Append(f.loose_meshes);
    loose_debris_.Touches(f.camera_pos, 32.0f, f.loose_touches);
    falling_trees_.Append(f.loose_meshes);
}
