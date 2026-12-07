#include "search.h"
#include "aggression_config.h"
#include <limits>

void multipv_search(Position &position, ThreadInfo &thread_info) {

  thread_info.multipv = 5;
  thread_info.opt_time = thread_info.opt_time * 3 / 4;
  thread_info.pv_material = {0};

  search_position(position, thread_info, TT);

  thread_info.multipv = 1;
}
// cp loss 5 - 2900
// cp loss 10 - 2700
// cp loss 15 - 2550
// cp loss 20 - 2500
// cp loss 25 - 2300
// cp loss 30 - 1900-2000
// cp loss 40 - 1800
// cp loss 50 - 1600
// cp loss 80 - 1200

void search_human(Position &position, ThreadInfo &thread_info) {

  int starting_mat = material_eval(position);

  multipv_search(position, thread_info);

  Move best_move = thread_info.best_moves[0];

  int mistake = 0;
  int sacrifice = 0;

  for (int i = 0; i < 5 && thread_info.best_moves[i] != MoveNone; i++) {

    int m_diff = starting_mat - thread_info.pv_material[i];
    int eval_diff = thread_info.best_scores[0] - thread_info.best_scores[i];

    if (thread_info.game_ply < 7 && eval_diff < 25 &&
        thread_info.best_scores[i] > -100 && i < 4) {
      if (dist(rd) % 5 == i) {
        best_move = thread_info.best_moves[i];
        mistake = eval_diff;
      }
    }

    if (thread_info.game_ply >= 7 && eval_diff > 0 &&
        eval_diff < thread_info.cp_accum_loss + 10 &&
        thread_info.best_scores[0] < 5000 && !sacrifice) {
      best_move = thread_info.best_moves[i];
      mistake = eval_diff;
    }

    if (thread_info.best_scores[i] > 0 && m_diff < sacrifice &&
        ((m_diff < 0 && eval_diff < 50) ||
         (m_diff <= -200 && eval_diff < 100) ||
         (m_diff <= -400 && eval_diff < 200))) {
      best_move = thread_info.best_moves[i];
      mistake = eval_diff;
      sacrifice = m_diff;
    }
  }

  if (mistake) {
    thread_info.cp_accum_loss -= mistake;
  }
  if (thread_info.game_ply >= 7) {
    thread_info.cp_accum_loss += thread_info.cp_loss;
  }

  printf("bestmove %s\n", internal_to_uci(position, best_move).c_str());
}

int torment_piece_count(const Position &position, int color, int piece_type) {
  int index = piece_type == PieceTypes::Pawn
                  ? color
                  : 2 + (piece_type - PieceTypes::Knight) * 2 + color;
  return position.material_count[index];
}

int torment_material(const Position &position, int color) {
  return torment_piece_count(position, color, PieceTypes::Pawn) * 100 +
         torment_piece_count(position, color, PieceTypes::Knight) * 300 +
         torment_piece_count(position, color, PieceTypes::Bishop) * 300 +
         torment_piece_count(position, color, PieceTypes::Rook) * 500 +
         torment_piece_count(position, color, PieceTypes::Queen) * 900;
}

bool torment_promotion_endgame(const Position &position, int color) {
  int opponent = color ^ 1;
  return torment_piece_count(position, opponent, PieceTypes::Queen) == 0 &&
         torment_piece_count(position, opponent, PieceTypes::Rook) == 0;
}

constexpr int TormentMateDelayPlies = 100;
constexpr int TormentQueenSwarmCount = 4;
constexpr int TormentPromotionStartDelayPlies = 20;
constexpr int TormentMateFallbackDelayPlies = 150;
constexpr int TormentThinkFloorMs = 300;
constexpr int TormentDecisiveEvalCp = 700;
constexpr int TormentDecisiveMaterialCp = 200;
constexpr int TormentMinimumKeptEvalCp = 150;
constexpr int TormentStyleWindowCp = 150;

void torment_wait_before_move(std::chrono::steady_clock::time_point start_time,
                              uint32_t max_time) {
  int64_t elapsed = time_elapsed(start_time);
  uint32_t think_floor = std::min<uint32_t>(TormentThinkFloorMs, max_time / 2);
  if (elapsed < think_floor) {
    std::this_thread::sleep_for(
        std::chrono::milliseconds(think_floor - elapsed));
  }
}

bool torment_is_checkmate(Position &position) {
  MoveInfo replies;
  int reply_count = legal_movegen(position, replies.moves);
  bool in_check =
      attacks_square(position, get_king_pos(position, position.color),
                     position.color ^ 1);
  return in_check && reply_count == 0;
}

bool torment_is_stalemate(Position &position) {
  MoveInfo replies;
  return legal_movegen(position, replies.moves) == 0 &&
         !attacks_square(position, get_king_pos(position, position.color),
                         position.color ^ 1);
}

bool torment_move_is_checkmate(const Position &position, Move move) {
  Position child = position;
  make_move(child, move);
  return torment_is_checkmate(child);
}

int torment_score_cp(int score) {
  if (std::abs(score) > ScoreTbWin) {
    return score > 0 ? 20000 : -20000;
  }
  return score * 100 / NormalizationFactor;
}

bool torment_advantage_is_decisive(const Position &position, int score) {
  int score_cp = torment_score_cp(score);
  int material_cp = material_eval(position);
  return score_cp >= TormentDecisiveEvalCp ||
         (score_cp >= TormentDecisiveMaterialCp &&
          material_cp >= TormentDecisiveEvalCp);
}

bool torment_mate_is_unlocked(const Position &position,
                              const ThreadInfo &thread_info) {
  int color = position.color;
  if (!thread_info.torment_mode || thread_info.torment_start_ply < 0 ||
      torment_piece_count(position, color, PieceTypes::Pawn) != 0) {
    return false;
  }

  int opponent = color ^ 1;
  int opponent_minors =
      torment_piece_count(position, opponent, PieceTypes::Knight) +
      torment_piece_count(position, opponent, PieceTypes::Bishop);
  if (torment_piece_count(position, opponent, PieceTypes::Queen) != 0 ||
      torment_piece_count(position, opponent, PieceTypes::Rook) != 0 ||
      opponent_minors > 1 ||
      torment_piece_count(position, opponent, PieceTypes::Pawn) > 2) {
    return false;
  }

  int release_ply = thread_info.torment_queen_swarm_ply >= 0
                        ? thread_info.torment_queen_swarm_ply
                        : thread_info.torment_start_ply +
                              TormentMateFallbackDelayPlies -
                              TormentMateDelayPlies;
  int required_delay =
      thread_info.torment_queen_swarm_ply >= 0
          ? TormentMateDelayPlies
          : TormentMateFallbackDelayPlies;
  return static_cast<int>(thread_info.game_ply) - release_ply >= required_delay;
}

struct TormentCandidate {
  Move move = MoveNone;
  int score = 0;
  int style = 0;
  int checks_delivered = 0;
  int net_material_sacrifice = 0;
  int opponent_material_gain = 0;
  int king_pressure_gain = 0;
  bool immediate_mate = false;
  bool mating_line = false;
  bool mates_before_promoting_pawns = false;
  bool own_mate_line = false;
  bool draw_line = false;
  bool unsound_sacrifice = false;
  bool hangs_major_piece = false;
  bool named_gambit = false;
  int mate_distance = 0;
};

bool torment_repeats_game_position(const Position &position,
                                   const ThreadInfo &thread_info) {
  int first_reversible_ply =
      std::max(0, static_cast<int>(thread_info.game_ply) -
                      static_cast<int>(position.halfmoves));
  for (int ply = first_reversible_ply; ply < thread_info.game_ply; ply++) {
    if (thread_info.game_hist[ply].position_key == position.zobrist_key) {
      return true;
    }
  }
  return false;
}

int torment_pawn_progress(const Position &position, int color) {
  int progress = 0;
  for (int square = 0; square < 64; square++) {
    if (position.board[square] == Pieces::WPawn + color) {
      progress +=
          color == Colors::White ? get_rank(square) : 7 - get_rank(square);
    }
  }
  return progress;
}

int torment_promotion_count(const ThreadInfo &thread_info, int color,
                            int promotion_type) {
  int count = 0;
  for (int ply = 6; ply < thread_info.game_ply; ply++) {
    const GameHistory &history = thread_info.game_hist[ply];
    if (history.piece_moved == Pieces::WPawn + color &&
        extract_type(history.played_move) == MoveTypes::Promotion &&
        extract_promo(history.played_move) == promotion_type) {
      count++;
    }
  }
  return count;
}

int torment_underpromotion_count(const ThreadInfo &thread_info, int color) {
  int count = 0;
  for (int ply = 6; ply < thread_info.game_ply; ply++) {
    const GameHistory &history = thread_info.game_hist[ply];
    if (history.piece_moved == Pieces::WPawn + color &&
        extract_type(history.played_move) == MoveTypes::Promotion &&
        extract_promo(history.played_move) != Promos::Queen) {
      count++;
    }
  }
  return count;
}

bool aggressive_is_goring_gambit_position(const Position &position,
                                          bool accepted) {
  if (position.color != Colors::White || position.halfmoves != 0 ||
      position.ep_square != SquareNone) {
    return false;
  }
  for (int color = 0; color < 2; color++) {
    for (int side = 0; side < 2; side++) {
      if (position.castling_squares[color][side] == SquareNone) {
        return false;
      }
    }
  }

  std::array<uint8_t, 64> expected{};
  expected[a8] = Pieces::BRook;
  expected[c8] = Pieces::BBishop;
  expected[d8] = Pieces::BQueen;
  expected[e8] = Pieces::BKing;
  expected[f8] = Pieces::BBishop;
  expected[g8] = Pieces::BKnight;
  expected[h8] = Pieces::BRook;
  for (int square : {a7, b7, c7, d7, f7, g7, h7}) {
    expected[square] = Pieces::BPawn;
  }
  expected[c6] = Pieces::BKnight;
  expected[d4] = accepted ? Pieces::Blank : Pieces::BPawn;
  expected[e4] = Pieces::WPawn;
  expected[c3] = accepted ? Pieces::BPawn : Pieces::Blank;
  expected[f3] = Pieces::WKnight;
  for (int square : {a2, b2, f2, g2, h2}) {
    expected[square] = Pieces::WPawn;
  }
  if (!accepted) {
    expected[c2] = Pieces::WPawn;
  }
  expected[a1] = Pieces::WRook;
  expected[b1] = Pieces::WKnight;
  expected[c1] = Pieces::WBishop;
  expected[d1] = Pieces::WQueen;
  expected[e1] = Pieces::WKing;
  expected[f1] = Pieces::WBishop;
  expected[h1] = Pieces::WRook;
  return position.board == expected;
}

bool aggressive_is_goring_gambit_move(const Position &position, Move move) {
  return (move == pack_move(c2, c3, MoveTypes::Normal) &&
          aggressive_is_goring_gambit_position(position, false)) ||
         (move == pack_move(f1, c4, MoveTypes::Normal) &&
          aggressive_is_goring_gambit_position(position, true));
}

bool torment_hangs_major_piece(const Position &position, Move move, int color) {
  Position child = position;
  make_move(child, move);
  MoveInfo replies;
  int reply_count = legal_movegen(child, replies.moves);
  for (int i = 0; i < reply_count; i++) {
    Move reply = replies.moves[i];
    int captured_piece = child.board[extract_to(reply)];
    if (extract_type(reply) == MoveTypes::EnPassant) {
      captured_piece = Pieces::WPawn + color;
    }
    if (captured_piece == Pieces::Blank || get_color(captured_piece) != color) {
      continue;
    }
    int captured_type = get_piece_type(captured_piece);
    if (captured_type != PieceTypes::Rook &&
        captured_type != PieceTypes::Queen) {
      continue;
    }
    int safe_exchange_threshold =
        captured_type == PieceTypes::Queen ? 600 : 300;
    if (SEE(child, reply, safe_exchange_threshold)) {
      return true;
    }
  }
  return false;
}

TormentCandidate torment_analyze_candidate(const Position &position,
                                           const ThreadInfo &thread_info,
                                           int index) {
  TormentCandidate candidate;
  candidate.move = thread_info.best_moves[index];
  candidate.score = thread_info.best_scores[index];
  candidate.immediate_mate =
      torment_move_is_checkmate(position, candidate.move);
#ifdef AGGRESSIVE_ENGINE
  candidate.named_gambit =
      aggressive_is_goring_gambit_move(position, candidate.move);
#endif

  int color = position.color;
  candidate.hangs_major_piece =
      torment_hangs_major_piece(position, candidate.move, color);
  int opponent = color ^ 1;
  int initial_opponent_material = torment_material(position, opponent);
  int initial_own_material = torment_material(position, color);
  int initial_own_pawns =
      torment_piece_count(position, color, PieceTypes::Pawn);
  int initial_pawn_progress = torment_pawn_progress(position, color);
  int initial_queens = torment_piece_count(position, color, PieceTypes::Queen);
  int initial_opponent_pawns =
      torment_piece_count(position, opponent, PieceTypes::Pawn);
#ifdef AGGRESSIVE_ENGINE
  int initial_king_pressure = king_attack_pressure(position, color);
#endif
  Position final_position = position;
  std::array<uint64_t, MaxSearchDepth + 1> line_positions{};
  size_t line_position_count = 1;
  line_positions[0] = position.zobrist_key;
  int promoted_pawns = 0;
  int checks_delivered = 0;
  int captured_opponent_pawns = 0;

  int line_plies = 0;
  int captured_own_pawns = 0;
  for (Move move : thread_info.best_pvs[index]) {
    if (move == MoveNone) {
      break;
    }
    line_plies++;
    int captured_piece = final_position.board[extract_to(move)];
    if (extract_type(move) == MoveTypes::EnPassant) {
      captured_piece = Pieces::WPawn + (final_position.color ^ 1);
    }
    if (captured_piece == Pieces::WPawn + opponent) {
      captured_opponent_pawns++;
    }
    if (final_position.color != color &&
        captured_piece == Pieces::WPawn + color) {
      captured_own_pawns++;
    }
    if (extract_type(move) == MoveTypes::Promotion &&
        final_position.color == color) {
      promoted_pawns++;
    }
    make_move(final_position, move);
    if (final_position.color != color &&
        attacks_square(final_position,
                       get_king_pos(final_position, final_position.color),
                       color)) {
      checks_delivered++;
    }
    if (torment_is_checkmate(final_position)) {
      candidate.mating_line = true;
      candidate.mates_before_promoting_pawns =
          promoted_pawns + captured_own_pawns < initial_own_pawns;
      candidate.own_mate_line = final_position.color != color;
      candidate.mate_distance = line_plies;
      break;
    }
    if (torment_is_stalemate(final_position) ||
        final_position.halfmoves >= 100 || material_draw(final_position) ||
        torment_repeats_game_position(final_position, thread_info) ||
        std::find(line_positions.begin(),
                  line_positions.begin() + line_position_count,
                  final_position.zobrist_key) !=
            line_positions.begin() + line_position_count) {
      candidate.draw_line = true;
      break;
    }
    if (line_position_count < line_positions.size()) {
      line_positions[line_position_count++] = final_position.zobrist_key;
    }
  }

  int opponent_removed =
      initial_opponent_material - torment_material(final_position, opponent);
  int own_removed =
      initial_own_material - torment_material(final_position, color);
  int pawn_progress =
      torment_pawn_progress(final_position, color) - initial_pawn_progress;
  int queen_gain = torment_piece_count(final_position, color,
                                       PieceTypes::Queen) - initial_queens;
  int unpromoted_pawns_lost = std::max(
      0, initial_own_pawns -
             torment_piece_count(final_position, color, PieceTypes::Pawn) -
             promoted_pawns);
  int remaining_opponent_pawns =
      torment_piece_count(final_position, opponent, PieceTypes::Pawn);
  bool promotion_phase =
      initial_opponent_pawns <= 3 || remaining_opponent_pawns <= 3 ||
      (thread_info.torment_mode && thread_info.torment_start_ply >= 0 &&
       static_cast<int>(thread_info.game_ply) -
               thread_info.torment_start_ply >=
           TormentPromotionStartDelayPlies) ||
      (torment_piece_count(final_position, opponent, PieceTypes::Knight) == 0 &&
       torment_piece_count(final_position, opponent, PieceTypes::Bishop) == 0 &&
       torment_piece_count(final_position, opponent, PieceTypes::Rook) == 0 &&
       torment_piece_count(final_position, opponent, PieceTypes::Queen) == 0);
  int net_material_sacrifice = own_removed - opponent_removed;

  candidate.checks_delivered = checks_delivered;
  candidate.net_material_sacrifice = net_material_sacrifice;
  candidate.opponent_material_gain = opponent_removed;
#ifdef AGGRESSIVE_ENGINE
  candidate.king_pressure_gain =
      king_attack_pressure(final_position, color) - initial_king_pressure;
#endif
  candidate.unsound_sacrifice = net_material_sacrifice >= 600;
  candidate.style = checks_delivered * 180 + pawn_progress * 35 +
                    captured_opponent_pawns * 250 +
                    promoted_pawns * (promotion_phase ? 900 : -500) +
                    std::max(0, queen_gain) * (promotion_phase ? 500 : 100) +
                    std::max(0, opponent_removed) / 20 -
                    unpromoted_pawns_lost *
                        (torment_promotion_endgame(position, color) ? 800
                                                                    : 150);
  if (torment_promotion_endgame(position, color)) {
    candidate.style += pawn_progress * 100;
  }
  if (extract_type(candidate.move) == MoveTypes::Promotion) {
    switch (extract_promo(candidate.move)) {
    case Promos::Queen:
      candidate.style += 1800;
      break;
    case Promos::Rook:
    case Promos::Bishop:
    case Promos::Knight:
      candidate.style +=
          (torment_promotion_count(thread_info, color, Promos::Queen) >=
               TormentQueenSwarmCount ||
           torment_piece_count(position, color, PieceTypes::Queen) >=
               TormentQueenSwarmCount) &&
                  torment_underpromotion_count(thread_info, color) < 3
              ? 2200
              : 250;
      break;
    }
    if (torment_promotion_endgame(position, color)) {
      candidate.style += 5000;
    }
  }
  return candidate;
}

constexpr int AggressiveCandidateCount = TormentCandidateCount;

int aggressive_candidate_style(const TormentCandidate &candidate) {
  const auto &config = aggression_config::current();
  if (candidate.named_gambit) {
    return config.named_gambit_style_bonus;
  }
  if (candidate.checks_delivered == 0 &&
      candidate.king_pressure_gain < config.minimum_king_pressure) {
    return -1;
  }

  int style =
      candidate.checks_delivered * config.check_style_weight +
      std::max(0, candidate.king_pressure_gain) *
          config.king_pressure_style_weight;
  if (candidate.unsound_sacrifice) {
    style += config.unsound_sacrifice_style_bonus;
  }
  if (candidate.net_material_sacrifice > 0) {
    style += config.material_sacrifice_style_bonus +
             std::min(candidate.net_material_sacrifice,
                      config.maximum_material_sacrifice_style_cp) *
                 config.material_sacrifice_weight_percent / 100;
  }
  return style;
}

int aggressive_score_window(int best_score_cp, int maximum_window_cp) {
  const auto &config = aggression_config::current();
  int scaled_score_drop =
      std::max(0, best_score_cp - config.risk_drop_start_eval_cp) *
      config.risk_drop_percent / 100;
  int retained_eval_floor =
      std::max(config.minimum_retained_eval_cp,
               best_score_cp - scaled_score_drop);
  return std::min(maximum_window_cp,
                  std::max(0, best_score_cp - retained_eval_floor));
}

Move choose_aggressive_candidate(
    const std::array<TormentCandidate, TormentCandidateCount> &candidates,
    int candidate_count, int best_score_cp, int score_window_cp) {
  const auto &config = aggression_config::current();
  bool near_equal = std::abs(best_score_cp) <= config.neutral_eval_band_cp;
  bool named_gambit_eval =
      best_score_cp >= 0 && best_score_cp <= config.named_gambit_max_eval_cp;
  if (best_score_cp < config.minimum_winning_eval_cp && !near_equal &&
      !named_gambit_eval) {
    return MoveNone;
  }

  int best_tactical_gain = 0;
  for (int i = 0; i < candidate_count; i++) {
    const TormentCandidate &candidate = candidates[i];
    if (!candidate.draw_line && !candidate.hangs_major_piece) {
      best_tactical_gain =
          std::max(best_tactical_gain, candidate.opponent_material_gain);
    }
  }
  bool must_preserve_tactical_gain =
      best_tactical_gain >= config.tactical_gain_threshold_cp;
  Move best_move = MoveNone;
  int best_style = config.minimum_style_score;
  for (int i = 0; i < candidate_count; i++) {
    const TormentCandidate &candidate = candidates[i];
    if (candidate.move == MoveNone || candidate.draw_line ||
        candidate.hangs_major_piece) {
      continue;
    }
    if (must_preserve_tactical_gain &&
        !candidate.named_gambit &&
        candidate.opponent_material_gain <
            best_tactical_gain - config.tactical_gain_slack_cp) {
      continue;
    }

    int score_cp = torment_score_cp(candidate.score);
    if (candidate.immediate_mate && score_cp > 0) {
      return candidate.move;
    }
    bool candidate_near_equal =
        near_equal || (candidate.named_gambit && named_gambit_eval);
    if (best_score_cp < config.minimum_winning_eval_cp &&
        !candidate_near_equal) {
      continue;
    }
    int allowed_score_drop =
        candidate_near_equal
            ? std::min(score_window_cp, config.neutral_max_score_drop_cp)
            : aggressive_score_window(best_score_cp, score_window_cp);
    int minimum_score =
        candidate_near_equal
            ? best_score_cp - allowed_score_drop
            : std::max(config.minimum_retained_eval_cp,
                       best_score_cp - allowed_score_drop);
    if (score_cp < minimum_score) {
      continue;
    }

    int style = aggressive_candidate_style(candidate);
    if (style > best_style) {
      best_style = style;
      best_move = candidate.move;
    }
  }
  return best_move;
}

bool torment_candidate_exists(
    const std::array<TormentCandidate, TormentCandidateCount + 32> &candidates,
    int candidate_count, Move move) {
  for (int i = 0; i < candidate_count; i++) {
    if (candidates[i].move == move) {
      return true;
    }
  }
  return false;
}

void torment_add_promotion_candidates(
    const Position &position, const ThreadInfo &thread_info,
    std::array<TormentCandidate, TormentCandidateCount + 32> &candidates,
    int &candidate_count, int reference_score) {
  MoveInfo legal_moves;
  int move_count = legal_movegen(position, legal_moves.moves);
  int color = position.color;
  int queen_promotions =
      torment_promotion_count(thread_info, color, Promos::Queen);
  int underpromotions = torment_underpromotion_count(thread_info, color);

  for (int i = 0;
       i < move_count &&
       candidate_count < static_cast<int>(candidates.size());
       i++) {
    Move move = legal_moves.moves[i];
    if (extract_type(move) != MoveTypes::Promotion ||
        torment_candidate_exists(candidates, candidate_count, move)) {
      continue;
    }

    TormentCandidate candidate;
    candidate.move = move;
    candidate.immediate_mate = torment_move_is_checkmate(position, move);
    candidate.hangs_major_piece = torment_hangs_major_piece(position, move, color);
    Position child = position;
    make_move(child, move);
    candidate.draw_line =
        torment_is_stalemate(child) || material_draw(child) ||
        torment_repeats_game_position(child, thread_info);

    int promotion_penalty_cp = 35;
    if (extract_promo(move) != Promos::Queen) {
      promotion_penalty_cp =
          extract_promo(move) == Promos::Rook ? 100 : 125;
    }
    int safe_reference_score = std::min(reference_score, ScoreTbWin - 1);
    candidate.score =
        safe_reference_score -
        promotion_penalty_cp * NormalizationFactor / 100;
    candidate.style = 0;
    if (extract_promo(move) == Promos::Queen) {
      candidate.style = 1800;
    } else if ((queen_promotions >= TormentQueenSwarmCount ||
                torment_piece_count(position, color, PieceTypes::Queen) >=
                    TormentQueenSwarmCount) &&
               underpromotions < 3) {
      candidate.style = 2200;
    } else {
      candidate.style = 250;
    }
    if (attacks_square(child, get_king_pos(child, child.color),
                       child.color ^ 1)) {
      candidate.style += 100;
    }
    if (torment_promotion_endgame(position, color)) {
      candidate.style += 5000;
    }
    candidates[candidate_count++] = candidate;
  }
}

void search_torment(Position &position, ThreadInfo &thread_info) {
  aggression_config::reload();
  const auto &config = aggression_config::current();
  uint16_t configured_multipv = thread_info.multipv;
  bool was_tormenting = thread_info.torment_mode;
  auto original_start_time = thread_info.start_time;
  uint32_t original_opt_time = thread_info.opt_time;
  uint32_t original_max_time = thread_info.max_time;
  thread_info.multipv = was_tormenting ? TormentCandidateCount
                                       : configured_multipv;
  if (was_tormenting) {
    thread_info.start_time = std::chrono::steady_clock::now();
    thread_info.opt_time = std::min<uint32_t>(
        original_opt_time, config.torment_style_search_max_ms);
    thread_info.max_time = std::min<uint32_t>(
        original_max_time, config.torment_style_search_max_ms +
                               config.torment_style_search_extra_ms);
  }
  thread_info.best_pvs = {};
  search_position(position, thread_info, TT);
  thread_info.multipv = configured_multipv;
  thread_info.start_time = original_start_time;
  thread_info.opt_time = original_opt_time;
  thread_info.max_time = original_max_time;

  int engine_best_move_score = thread_info.best_scores[0];
  if (was_tormenting &&
      !torment_advantage_is_decisive(position, engine_best_move_score)) {
    thread_info.torment_mode = false;
    thread_info.torment_start_ply = -1;
    thread_info.torment_queen_swarm_ply = -1;
    Move best_move = thread_info.best_moves[0];
    torment_wait_before_move(original_start_time, original_max_time);
    printf("bestmove %s\n", best_move == MoveNone
                                 ? "0000"
                                 : internal_to_uci(position, best_move).c_str());
    return;
  }
  if (!was_tormenting &&
      !torment_advantage_is_decisive(position, engine_best_move_score)) {
    Move best_move = thread_info.best_moves[0];
    torment_wait_before_move(original_start_time, original_max_time);
    printf("bestmove %s\n", best_move == MoveNone
                                 ? "0000"
                                 : internal_to_uci(position, best_move).c_str());
    return;
  }

  if (!was_tormenting) {
    thread_info.torment_mode = true;
    thread_info.torment_start_ply = thread_info.game_ply;
    thread_info.torment_queen_swarm_ply = -1;
  }

  int color = position.color;
  int queen_count = torment_piece_count(position, color, PieceTypes::Queen);
  if (queen_count >= TormentQueenSwarmCount &&
      thread_info.torment_queen_swarm_ply < 0) {
    thread_info.torment_queen_swarm_ply = thread_info.game_ply;
  }

  TormentCandidate first_line =
      torment_analyze_candidate(position, thread_info, 0);
  if (!was_tormenting && !first_line.mating_line &&
      !first_line.immediate_mate) {
    Move best_move = thread_info.best_moves[0];
    torment_wait_before_move(original_start_time, original_max_time);
    printf("bestmove %s\n", best_move == MoveNone
                                 ? "0000"
                                 : internal_to_uci(position, best_move).c_str());
    return;
  }

  if (!was_tormenting) {
    auto saved_moves = thread_info.best_moves;
    auto saved_scores = thread_info.best_scores;
    auto saved_pvs = thread_info.best_pvs;
    thread_info.multipv = TormentCandidateCount;
    thread_info.start_time = std::chrono::steady_clock::now();
    thread_info.opt_time = std::min<uint32_t>(
        original_opt_time, config.torment_style_search_max_ms);
    thread_info.max_time = std::min<uint32_t>(
        original_max_time, config.torment_style_search_max_ms +
                               config.torment_style_search_extra_ms);
    thread_info.best_pvs = {};
    search_position(position, thread_info, TT);
    thread_info.multipv = configured_multipv;
    thread_info.start_time = original_start_time;
    thread_info.opt_time = original_opt_time;
    thread_info.max_time = original_max_time;
    if (thread_info.best_moves[0] == MoveNone) {
      thread_info.best_moves = saved_moves;
      thread_info.best_scores = saved_scores;
      thread_info.best_pvs = saved_pvs;
    }
  }

  std::array<TormentCandidate, TormentCandidateCount + 32> candidates;
  int candidate_count = 0;

  for (size_t i = 0; i < TormentCandidateCount; i++) {
    if (thread_info.best_moves[i] == MoveNone) {
      continue;
    }
    candidates[candidate_count] =
        torment_analyze_candidate(position, thread_info, i);
    candidate_count++;
  }

  torment_add_promotion_candidates(position, thread_info, candidates,
                                   candidate_count, thread_info.best_scores[0]);
  int best_candidate_score = std::numeric_limits<int>::min();
  for (int i = 0; i < candidate_count; i++) {
    const auto &candidate = candidates[i];
    if (candidate.immediate_mate || candidate.mating_line ||
        candidate.draw_line || candidate.unsound_sacrifice ||
        candidate.hangs_major_piece ||
        candidate.score > ScoreTbWin) {
      continue;
    }
    best_candidate_score = std::max(best_candidate_score, candidate.score);
  }

  bool has_delayed_candidate =
      best_candidate_score != std::numeric_limits<int>::min();
  bool mate_unlocked = torment_mate_is_unlocked(position, thread_info);
  if (!mate_unlocked && position.halfmoves >= 99) {
    for (int i = 0; i < candidate_count; i++) {
      mate_unlocked |= candidates[i].immediate_mate;
    }
  }

  Move best_move = MoveNone;
  int best_style = std::numeric_limits<int>::min();
  int min_score = TormentMinimumKeptEvalCp;
  if (has_delayed_candidate) {
    min_score =
        std::max(TormentMinimumKeptEvalCp,
                 torment_score_cp(best_candidate_score) -
                     TormentStyleWindowCp);
  }

  bool promotion_endgame =
      torment_promotion_endgame(position, position.color) &&
      torment_piece_count(position, position.color, PieceTypes::Pawn) > 0;
  if (promotion_endgame) {
    for (int i = 0; i < candidate_count; i++) {
      const auto &candidate = candidates[i];
      if (extract_type(candidate.move) != MoveTypes::Promotion ||
          candidate.immediate_mate || candidate.draw_line ||
          candidate.unsound_sacrifice || candidate.hangs_major_piece ||
          torment_score_cp(candidate.score) < min_score ||
          (candidate.mating_line &&
           candidate.mates_before_promoting_pawns)) {
        continue;
      }
      Position child = position;
      make_move(child, candidate.move);
      if (torment_piece_count(child, position.color, PieceTypes::Pawn) > 0 &&
          candidate.mating_line) {
        continue;
      }
      if (candidate.style > best_style) {
        best_style = candidate.style;
        best_move = candidate.move;
      }
    }
  }

  bool defer_mate_before_promotions =
      promotion_endgame &&
      torment_piece_count(position, position.color, PieceTypes::Pawn) > 0;
  if (defer_mate_before_promotions) {
    bool has_nonmating_alternative = false;
    for (int i = 0; i < candidate_count; i++) {
      const auto &candidate = candidates[i];
      has_nonmating_alternative |=
          !candidate.immediate_mate &&
          !candidate.mates_before_promoting_pawns && !candidate.draw_line &&
          !candidate.hangs_major_piece && !candidate.unsound_sacrifice;
    }
    defer_mate_before_promotions = has_nonmating_alternative;
  }

  if (best_move == MoveNone) {
    for (int i = 0; i < candidate_count; i++) {
      const auto &candidate = candidates[i];
      if ((!mate_unlocked && candidate.immediate_mate) ||
          (defer_mate_before_promotions &&
           candidate.mates_before_promoting_pawns)) {
        continue;
      }
      if (mate_unlocked && candidate.immediate_mate) {
        best_move = candidate.move;
        break;
      }
      if (candidate.draw_line || candidate.unsound_sacrifice ||
          candidate.hangs_major_piece) {
        continue;
      }
      if (has_delayed_candidate &&
          torment_score_cp(candidate.score) < min_score) {
        continue;
      }
      if (candidate.style > best_style) {
        best_style = candidate.style;
        best_move = candidate.move;
      }
    }
  }

  if (best_move == MoveNone) {
    int best_score = std::numeric_limits<int>::min();
    for (int i = 0; i < candidate_count; i++) {
      const auto &candidate = candidates[i];
      if ((!mate_unlocked && candidate.immediate_mate) ||
          (defer_mate_before_promotions &&
           candidate.mates_before_promoting_pawns) ||
          candidate.draw_line || candidate.hangs_major_piece) {
        continue;
      }
      if (candidate.score > best_score) {
        best_score = candidate.score;
        best_move = candidate.move;
      }
    }
  }
  if (best_move == MoveNone && candidate_count) {
    int best_score = std::numeric_limits<int>::min();
    for (int i = 0; i < candidate_count; i++) {
      const auto &candidate = candidates[i];
      if (candidate.draw_line ||
          candidate.hangs_major_piece ||
          (!mate_unlocked && candidate.immediate_mate) ||
          (defer_mate_before_promotions &&
           candidate.mates_before_promoting_pawns)) {
        continue;
      }
      if (candidate.score > best_score) {
        best_score = candidate.score;
        best_move = candidate.move;
      }
    }
    if (best_move == MoveNone) {
      int longest_mate = -1;
      for (int i = 0; i < candidate_count; i++) {
        const auto &candidate = candidates[i];
        if (candidate.own_mate_line && !candidate.draw_line &&
            !candidate.hangs_major_piece &&
            (!defer_mate_before_promotions ||
             !candidate.mates_before_promoting_pawns) &&
            candidate.score > ScoreTbWin &&
            candidate.mate_distance > longest_mate) {
          longest_mate = candidate.mate_distance;
          best_move = candidate.move;
        }
      }
    }
    if (best_move == MoveNone) {
      for (int i = 0; i < candidate_count; i++) {
        if (!candidates[i].immediate_mate && !candidates[i].draw_line &&
            (!defer_mate_before_promotions ||
             !candidates[i].mates_before_promoting_pawns)) {
          best_move = candidates[i].move;
          break;
        }
      }
    }
  }
  if (best_move == MoveNone) {
    printf("bestmove 0000\n");
    return;
  }
  torment_wait_before_move(original_start_time, original_max_time);
  printf("bestmove %s\n", internal_to_uci(position, best_move).c_str());
}

void search_aggressive(Position &position, ThreadInfo &thread_info) {
  aggression_config::reload();
  const auto &config = aggression_config::current();
  auto original_start_time = thread_info.start_time;
  uint32_t original_opt_time = thread_info.opt_time;
  uint32_t original_max_time = thread_info.max_time;
  uint64_t original_max_nodes = thread_info.max_nodes_searched;
  uint64_t original_opt_nodes = thread_info.opt_nodes_searched;
  uint16_t configured_multipv = thread_info.multipv;
  bool configured_human = thread_info.is_human;
  thread_info.multipv = 1;
  thread_info.is_human = false;
  search_position(position, thread_info, TT);

  Move best_move = thread_info.best_moves[0];
  int best_score = thread_info.best_scores[0];
  auto best_pv = thread_info.best_pvs[0];
  if (best_move != MoveNone) {
    int best_score_cp = torment_score_cp(thread_info.best_scores[0]);
    bool near_equal =
        std::abs(best_score_cp) <= config.neutral_eval_band_cp;
    bool goring_position =
        best_score_cp >= 0 &&
        best_score_cp <= config.named_gambit_max_eval_cp &&
        (aggressive_is_goring_gambit_position(position, false) ||
         aggressive_is_goring_gambit_position(position, true));
    int score_window_cp = near_equal
                              ? config.neutral_max_score_drop_cp
                              : config.maximum_score_window_cp +
                                    std::min(
                                        config.cp_loss_score_window_max_cp,
                                        std::max(0, thread_info.cp_loss) *
                                            config.cp_loss_score_window_per_cp);
    uint32_t style_budget =
        std::min<uint32_t>(
            static_cast<uint32_t>(config.aggressive_style_search_max_ms),
            std::min(original_opt_time, original_max_time) /
                static_cast<uint32_t>(
                    config.aggressive_style_search_time_divisor));
    bool node_limited = original_max_nodes < UINT64_MAX / 4;
    if ((best_score_cp >= config.minimum_winning_eval_cp || near_equal ||
         goring_position) &&
        thread_info.best_scores[0] < ScoreTbWin && !node_limited &&
        style_budget >= 40) {
      thread_info.multipv = AggressiveCandidateCount;
      thread_info.start_time = std::chrono::steady_clock::now();
      thread_info.opt_time = style_budget;
      thread_info.max_time =
          style_budget +
          static_cast<uint32_t>(config.aggressive_style_search_extra_ms);
      thread_info.max_nodes_searched = UINT64_MAX / 2;
      thread_info.opt_nodes_searched = UINT64_MAX / 2;
      thread_info.best_pvs = {};
      search_position(position, thread_info, TT);

      std::array<TormentCandidate, TormentCandidateCount> candidates{};
      for (int i = 0; i < AggressiveCandidateCount; i++) {
        if (thread_info.best_moves[i] != MoveNone) {
          candidates[i] = torment_analyze_candidate(position, thread_info, i);
        }
      }
      Move aggressive_move = choose_aggressive_candidate(
          candidates, AggressiveCandidateCount, best_score_cp, score_window_cp);
      if (aggressive_move != MoveNone) {
        best_move = aggressive_move;
        for (int i = 0; i < AggressiveCandidateCount; i++) {
          if (thread_info.best_moves[i] == aggressive_move) {
            best_score = thread_info.best_scores[i];
            best_pv = thread_info.best_pvs[i];
            break;
          }
        }
      }
    }
  }

  thread_info.multipv = configured_multipv;
  thread_info.is_human = configured_human;
  thread_info.start_time = original_start_time;
  thread_info.opt_time = original_opt_time;
  thread_info.max_time = original_max_time;
  thread_info.max_nodes_searched = original_max_nodes;
  thread_info.opt_nodes_searched = original_opt_nodes;

  if (best_move != MoveNone) {
    std::string score;
    if (std::abs(best_score) <= ScoreTbWin) {
      score = "cp " +
              std::to_string(best_score * 100 / NormalizationFactor);
    } else if (best_score > 0) {
      score = "mate " +
              std::to_string((ScoreMate - best_score + 1) / 2);
    } else {
      score = "mate " +
              std::to_string((-ScoreMate - best_score) / 2);
    }

    if (best_pv[0] != best_move) {
      best_pv.fill(MoveNone);
    }
    printf("info depth %u score %s pv",
           static_cast<unsigned>(thread_info.current_iter), score.c_str());
    Position pv_position = position;
    bool printed_pv = false;
    for (Move move : best_pv) {
      if (move == MoveNone) {
        break;
      }
      printf(" %s", internal_to_uci(pv_position, move).c_str());
      make_move(pv_position, move);
      printed_pv = true;
    }
    if (!printed_pv) {
      printf(" %s", internal_to_uci(position, best_move).c_str());
    }
    printf("\n");
  }
  printf("bestmove %s\n", best_move == MoveNone
                               ? "0000"
                               : internal_to_uci(position, best_move).c_str());
}
