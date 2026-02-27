#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <thread>
#include <vector>
#include <sstream>
#include <netdb.h>
#include <queue>
#include <condition_variable>
#include <functional>
#include <mutex>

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

// --- BACKEND SE BAAT KARNE WALA FUNCTION ---
std::string send_to_backend(std::string hostname, int backend_port, std::string command) {
    int sock = 0;
    char buffer[1024] = {0};

    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;       // IPv4
    hints.ai_socktype = SOCK_STREAM; // TCP

    // Thread-safe DNS resolution
    std::string port_str = std::to_string(backend_port);
    if (getaddrinfo(hostname.c_str(), port_str.c_str(), &hints, &res) != 0) {
        return "ERROR: Could not resolve hostname (" + hostname + ")\n";
    }

    if ((sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol)) < 0) {
        freeaddrinfo(res);
        return "ERROR: Socket creation failed\n";
    }

    if (connect(sock, res->ai_addr, res->ai_addrlen) < 0) {
        close(sock);
        freeaddrinfo(res);
        return "ERROR: Backend Down (" + hostname + ")\n";
    }
    
    freeaddrinfo(res); // Memory leak bachane ke liye free karna zaruri hai

    send(sock, command.c_str(), command.length(), 0);
    int valread = read(sock, buffer, 1023); // 1023 padho taaki last mein \0 bacha rahe
    if (valread > 0) {
        buffer[valread] = '\0'; // Safe string termination
    }
    
    close(sock);
    return std::string(buffer);
}
// --- HTTP PARSER & HANDLER ---
void handle_client(int client_socket) {
    char buffer[4096] = {0};
    int valread = read(client_socket, buffer, 4096);
    
    if (valread <= 0) {
        close(client_socket);
        return;
    }

    std::string request(buffer);
    std::stringstream ss(request);
    std::string method, url;
    ss >> method >> url; 

    std::string response_body = "";
    int target_port = 0;
    std::string target_host = ""; 
    std::string backend_command = "";

    if (url.find("/set?") == 0) {
        target_port = 8080;
        target_host = "leader"; 
        size_t key_pos = url.find("key=");
        size_t val_pos = url.find("&value=");
        
        if (key_pos != std::string::npos && val_pos != std::string::npos) {
            std::string key = url.substr(key_pos + 4, val_pos - (key_pos + 4));
            std::string value = url.substr(val_pos + 7);
            backend_command = "SET " + key + " " + value;
        } else {
            response_body = "Error: Invalid URL format";
        }
    } 
    else if (url.find("/get?") == 0) {
        target_port = 8081;
        target_host = "follower"; 
        size_t key_pos = url.find("key=");
        if (key_pos != std::string::npos) {
            std::string key = url.substr(key_pos + 4);
            backend_command = "GET " + key;
        } else {
            response_body = "Error: Invalid URL format";
        }
    }
    else {
        response_body = "Welcome to C++ DB! Use /set or /get";
    }

    if (!backend_command.empty()) {
        std::string db_response = send_to_backend(target_host, target_port, backend_command);
        if (!db_response.empty() && db_response.back() == '\n') db_response.pop_back();
        response_body = db_response;
    }

    std::string http_response = 
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: " + std::to_string(response_body.length()) + "\r\n"
        "Connection: close\r\n"
        "\r\n" + 
        response_body;

    send(client_socket, http_response.c_str(), http_response.length(), 0);
    close(client_socket);
}

int main() {
    int PORT = 5000; 
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    
    sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    bind(server_fd, (struct sockaddr*)&address, sizeof(address));
    listen(server_fd, 4096); // HIGH BACKLOG FOR LOAD TESTING

    std::cout << "Optimized Load Balancer listening on Port " << PORT << "...\n";
    
    // Create a pool of 16 worker threads
    ThreadPool pool(16);

    while (true) {
        int addrlen = sizeof(address);
        int new_socket = accept(server_fd, (struct sockaddr*)&address, (socklen_t*)&addrlen);
        if (new_socket >= 0) {
            // Send connection to the thread pool instead of creating a new thread
            pool.enqueue([new_socket] { handle_client(new_socket); });
        }
    }
    return 0;
}