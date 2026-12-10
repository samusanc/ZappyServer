#include <iostream>
#include <csignal>
#include "Parser.hpp"
#include "TCPServer.hpp"
#include "Inventory.hpp"
#include "Team.hpp"
#include "Player.hpp"
#include "Game.hpp"
#include "Utils.hpp"

static volatile sig_atomic_t g_stop = 0;

static void handle_stop_signal(int) {
	g_stop = 1;
}

int main(int argc, char **argv) {
	std::signal(SIGPIPE, SIG_IGN);
	struct sigaction sa;
	std::memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handle_stop_signal;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;
	sigaction(SIGINT, &sa, nullptr);
	sigaction(SIGTERM, &sa, nullptr);
	sigaction(SIGQUIT, &sa, nullptr);

	Parser	parser(argc, argv);
	Game	game(&parser);

	TCPServer server(parser.getPort(), game);

	while (!game.get_end() && !g_stop) {
		game.run_tick();
		server.inputOutputComms();
	}
	
	return 0;
}
