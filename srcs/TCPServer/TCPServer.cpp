#include "TCPServer.hpp"

TCPServer::TCPServer(int port, Game &game): game(game), players(game.get_players_map()){

	createBindSocket(port);

	addToPoll(socketFd, POLLIN);
	addAdminToPoll();

	std::cout << "Server listening on port " << port << std::endl;
}

TCPServer::~TCPServer() {
	for (size_t i = 0; i < pollFds.size(); i++) {
		if (socketFd != pollFds[i].fd && pollFds[i].fd != STDIN_FILENO)
			close(pollFds[i].fd);
	}
	if (socketFd != -1) {
		close(socketFd);
	}
}

void	TCPServer::inputOutputComms() {
	players = game.get_players_map();
	for (size_t i = 0; i < pollFds.size(); i++) {
		int fd = pollFds[i].fd;
		if (fd == socketFd || fd == STDIN_FILENO) {
			pollFds[i].events = POLLIN;
			continue ;
		}
		auto it = players.find(fd);
		if (it != players.end() && it->second && it->second->get_pending_send_size() > 0)
			pollFds[i].events = POLLIN | POLLOUT;
		else
			pollFds[i].events = POLLIN;
	}

	int timeout_ms = static_cast<int>(game.get_tick_interval().count() / 2000000);
	if (timeout_ms < 1)
		timeout_ms = 1;
	else if (timeout_ms > 10)
		timeout_ms = 10;

	int	pollRet = poll(pollFds.data(), pollFds.size(), timeout_ms);
	if (pollRet == -1)
	{
		if (errno == EINTR) {
			this->game.set_end(true);
			return ;
		}
		exit(EXIT_FAILURE);
	}
	else if (pollRet > 0) {
		players = game.get_players_map();
		size_t count = pollFds.size();
		for (size_t i = 0; i < count && i < pollFds.size(); i++) {
			short revents = pollFds[i].revents;
			int fd = pollFds[i].fd;
			if (revents == 0)
				continue ;
			if (revents & (POLLIN | POLLHUP | POLLERR)) {
				if (fd == socketFd) {
					acceptClient();
					continue ;
				} else if (fd == STDIN_FILENO) {
					if (!readAdminData(&i)) return ;
					continue ;
				} else {
					size_t before = pollFds.size();
					readClientData(&i);
					if (pollFds.size() < before) {
						count = pollFds.size();
						continue ;
					}
				}
			}
			if (revents & POLLOUT) {
				auto it = players.find(fd);
				if (it != players.end() && it->second && it->second->get_pending_send_size() > 0) {
					ssize_t sent = send(fd, it->second->get_pending_send_data(), it->second->get_pending_send_size(), MSG_NOSIGNAL);
					if (sent > 0) {
						it->second->erase_send_buffer(static_cast<size_t>(sent));
						if (it->second->get_pending_send_size() == 0 && it->second->get_dead()) {
							disconnectClient(&i);
							count = pollFds.size();
						}
					} else if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
						disconnectClient(&i);
						count = pollFds.size();
					}
				}
			}
		}
	}
}

void	TCPServer::acceptClient() {
	int clientFd = accept(socketFd, NULL, NULL);
					
	if (clientFd < 0) {
		if (errno != EAGAIN && errno != EWOULDBLOCK)
			perror("accept");
		return ;
	}
	if (pollFds.size() < MAX_CLIENTS) {
		int flags = fcntl(clientFd, F_GETFL, 0);
		if (flags >= 0)
			fcntl(clientFd, F_SETFL, flags | O_NONBLOCK);
		addToPoll(clientFd, POLLIN | POLLOUT);	
		std::cout << "Client with fd " << clientFd << " accepted.\n";
		game.add_player_to_fdmap(clientFd, new Player(&this->game));
		players = game.get_players_map();
		players[clientFd]->set_sock_fd(clientFd);
		std::string tmp = "BIENVENUE\n";
		players[clientFd]->set_send_buffer(tmp);
		return ;
	}
	std::cerr << "Error: server: too many clients.\n";
	close(clientFd);
}

void	TCPServer::readClientData(size_t *idx) {
	char	buffer[4096];
					
	memset(buffer, 0, sizeof(buffer));
	ssize_t readBytes = recv(pollFds[*idx].fd, buffer, sizeof(buffer) - 1, 0);

	if (readBytes < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return ;
		std::cerr << "Error: server: Socket " << pollFds[*idx].fd << " is closed.\n";
		disconnectClient(idx);
	} else if (readBytes == 0) {
		disconnectClient(idx);
	} else {
		auto it = players.find(pollFds[*idx].fd);
		if (it != players.end() && it->second)
			it->second->add_buffer_or_parse_msg(std::string(buffer, static_cast<size_t>(readBytes)));
	}
}

void	TCPServer::disconnectClient(size_t *idx) {
	std::cout << "Client " << pollFds[*idx].fd << " disconnected.\n";
	auto it = game.get_players_map().find(pollFds[*idx].fd);
	if (it != game.get_players_map().end() && it->second)
		game.remove_player(it->second);
	close(pollFds[*idx].fd);
	poll_iterator it_poll = pollFds.begin();
	pollFds.erase(it_poll + *idx);
	--(*idx);
}

void	TCPServer::createBindSocket(int port) { //create and configure socket
	socketFd = socket(AF_INET, SOCK_STREAM, 0);
	if (socketFd == -1)
	{
		perror("socket");
		exit(EXIT_FAILURE);
	}

	int reuse = 1;
	if (setsockopt(socketFd, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof(reuse)) < 0)
	{
		perror("setsockopt(SO_REUSEADDR)");
		exit(EXIT_FAILURE);
	}

	memset(&server_addr, 0, sizeof(server_addr));
	server_addr.sin_family = AF_INET;
	server_addr.sin_port = htons(port);
	server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

	//upon successful socket creation, bind and start listening

	if (bind(socketFd, (struct sockaddr *)&server_addr, sizeof(server_addr)) == -1)
	{
		perror("bind");
		exit(EXIT_FAILURE);
	}

	if (listen(socketFd, 16) == -1)
	{
		perror("Listening failed");
		exit(EXIT_FAILURE);
	}
}

void	TCPServer::addToPoll(int fd, int flags) {
	pollfd	tmp;

	tmp.fd = fd;
	tmp.events = flags;
	tmp.revents = 0;

	pollFds.push_back(tmp);
}
