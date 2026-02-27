#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <map>
#include <sstream>
#include <vector>
#include <thread>
#include <mutex>
#include <netdb.h>
#include <fstream>
#include <queue>
#include <condition_variable>
#include <functional>

// --- THREAD POOL CLASS ---
class ThreadPool {
public:
    ThreadPool(size_t threads) {
        for (size_t i = 0; i < threads; ++i) {
            workers.emplace_back([this] {
                for (;;) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lock(this->queue_mutex);
                        this->condition.wait(lock, [this] { return this->stop || !this->tasks.empty(); });
                        if (this->stop && this->tasks.empty()) return;
                        task = std::move(this->tasks.front());
                        this->tasks.pop();
                    }
                    task();
                }
            });
        }
    }
    void enqueue(std::function<void()> task) {
        {
            std::unique_lock<std::mutex> lock(queue_mutex);
            tasks.emplace(std::move(task));
        }
        condition.notify_one();
    }
    ~ThreadPool() {
        {
            std::unique_lock<std::mutex> lock(queue_mutex);
            stop = true;
        }
        condition.notify_all();
        for (std::thread &worker : workers) worker.join();
    }
private:
    std::vector<std::thread> workers;
    std::queue<std::function<void()>> tasks;
    std::mutex queue_mutex;
    std::condition_variable condition;
    bool stop = false;
};

// Global Variables
std::map<std::string, std::string> kv_store;
std::mutex kv_lock;
int PORT = 8080; 

std::string get_filename() {
    return "data/db_" + std::to_string(PORT) + ".txt";
}

void save_to_file(std::string key, std::string value) {
    std::ofstream file(get_filename(), std::ios::app);
    if (file.is_open()) {
        file << key << " " << value << "\n";
        file.close();
    }
}

void load_data() {
    std::ifstream file(get_filename());
    std::string key, value;
    if (!file.is_open()) return;

    while (file >> key >> value) {
        kv_store[key] = value;
    }
    file.close();
}

void forward_to_follower(std::string key, std::string value) {
    if (PORT != 8080) return; 

    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo("follower", "8081", &hints, &res) != 0) {
        std::cerr << "Replication Error: Could not resolve 'follower'\n";
        return;
    }

    int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        freeaddrinfo(res);
        return;
    }

    struct timeval tv;
    tv.tv_sec = 1; 
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof tv);

    if (connect(sock, res->ai_addr, res->ai_addrlen) >= 0) {
        std::string command = "SET " + key + " " + value;
        send(sock, command.c_str(), command.length(), 0);
        std::cout << "Successfully replicated " << key << " to follower.\n";
    } else {
        std::cerr << "Replication Error: Connection to follower failed.\n";
    }
    
    close(sock);
    freeaddrinfo(res);
}

void handle_client(int client_socket) {
    char buffer[1024] = {0};
    int valread = read(client_socket, buffer, 1024);
    
    if (valread > 0) {
        std::string raw_input(buffer);
        if (!raw_input.empty() && raw_input.back() == '\n') raw_input.pop_back();
        if (!raw_input.empty() && raw_input.back() == '\r') raw_input.pop_back();

        std::stringstream ss(raw_input);
        std::string word;
        std::vector<std::string> parts;
        while (ss >> word) parts.push_back(word);

        std::string response = "";

        if (parts.size() > 0) {
            std::string command = parts[0];

            if (command == "SET") {
                if (parts.size() >= 3) {
                    std::string key = parts[1];
                    std::string value = parts[2];
                    
                    kv_lock.lock(); 
                    kv_store[key] = value;
                    save_to_file(key, value);
                    forward_to_follower(key, value);
                    kv_lock.unlock();
                    
                    response = "OK\n";
                } else response = "ERROR\n";
            } 
            else if (command == "GET") {
                if (parts.size() >= 2) {
                    std::string key = parts[1];
                    kv_lock.lock();
                    if (kv_store.find(key) != kv_store.end()) response = kv_store[key] + "\n";
                    else response = "NULL\n";
                    kv_lock.unlock();
                } else response = "ERROR\n";
            }
        }
        send(client_socket, response.c_str(), response.length(), 0);
    }
    close(client_socket);
}

int main(int argc, char const *argv[]) {
    if (argc > 1) {
        PORT = atoi(argv[1]);
    }

    load_data(); 

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) return -1;

    sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT); 

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
        std::cerr << "Bind failed! Port " << PORT << " in use.\n";
        return -1;
    }

    listen(server_fd, 4096); // HIGH BACKLOG
    std::cout << "Optimized Server listening on Port " << PORT << "...\n";

    ThreadPool pool(16); // 16 worker threads

    while (true) {
        int addrlen = sizeof(address);
        int new_socket = accept(server_fd, (struct sockaddr*)&address, (socklen_t*)&addrlen);
        if (new_socket >= 0) {
            pool.enqueue([new_socket] { handle_client(new_socket); });
        }
    }
    return 0;
}