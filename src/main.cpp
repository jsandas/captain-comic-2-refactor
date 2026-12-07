#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>

#include "comic2/audio.hpp"
#include "comic2/bootstrap.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/oracle.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"

namespace {

struct CliOptions {
  bool smoke_test = false;
  bool debug_mode = false;
  bool debug_audio_log = false;
  std::string replay_path;
  std::filesystem::path root = std::filesystem::current_path();
};

CliOptions parse_cli_options(int argc, char **argv) {
  CliOptions opts{};
  bool has_root = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--smoke-test") {
      opts.smoke_test = true;
    } else if (arg == "--debug") {
      opts.debug_mode = true;
    } else if (arg == "--debug-audio-log") {
      opts.debug_audio_log = true;
    } else if (arg == "--replay" && i + 1 < argc) {
      opts.replay_path = argv[++i];
    } else if (!arg.empty() && arg[0] != '-' && !has_root) {
      opts.root = std::filesystem::path(arg);
      has_root = true;
    }
  }
  return opts;
}

} // namespace

int main(int argc, char **argv) {
  try {
    const CliOptions cli = parse_cli_options(argc, argv);

#ifdef COMIC2_USE_SDL2
    comic2::Sdl2FramePresenter presenter(640, 400);
#else
    comic2::MemoryFramePresenter presenter;
#endif
    auto audio_backend = comic2::make_default_audio_backend();

    if (cli.smoke_test) {
      comic2::RuntimeState state = comic2::make_default_runtime_state();
      comic2::GameDispatcher dispatcher =
          comic2::make_default_game_dispatcher();
      std::vector<comic2::InputState> inputs(4);
      inputs[0].right_pressed = true;
      inputs[1].right_pressed = true;
      inputs[2].jump_pressed = true;
      inputs[3].down_pressed = true;
      const auto snapshots =
          comic2::capture_runtime_snapshots(state, dispatcher, inputs);
      std::cout << "smoke-test snapshots=" << snapshots.size() << "\n";
      return 0;
    }

    if (!cli.replay_path.empty()) {
      std::ifstream replay_stream(cli.replay_path);
      if (!replay_stream) {
        std::cerr << "oracle replay file not found: " << cli.replay_path
                  << "\n";
        return 2;
      }
      std::ostringstream replay_buffer;
      replay_buffer << replay_stream.rdbuf();
      const auto parsed = comic2::parse_replay_log(replay_buffer.str());
      std::cout << "oracle replay parsed_snapshots=" << parsed.size() << "\n";
      return 0;
    }

    // Run until user quits (frame budget is effectively unbounded)
    const auto frame_interval = comic2::read_bootstrap_frame_interval();
    const auto loop_summary = comic2::run_integrated_bootstrap_loop(
        cli.root, presenter, std::numeric_limits<int>::max(), frame_interval,
        audio_backend.get(), cli.debug_mode, cli.debug_audio_log);

    std::cout << "render loop complete: frames_rendered="
              << loop_summary.loop.frames_rendered
              << " ticks_processed=" << loop_summary.loop.ticks_processed
              << " last_stage="
              << comic2::to_string(loop_summary.loop.last_stage)
              << " quit_requested=" << std::boolalpha
              << loop_summary.loop.quit_requested << std::noboolalpha
              << " avg_frame_us=" << loop_summary.loop.average_frame_time_us
              << " max_frame_us=" << loop_summary.loop.max_frame_time_us
              << " est_state_bytes=" << loop_summary.loop.estimated_state_bytes
              << "\n";
    return 0;
  } catch (const std::exception &ex) {
    std::cerr << "error: " << ex.what() << "\n";
    return 1;
  }
}
