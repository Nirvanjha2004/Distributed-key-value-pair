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
// --- BACKEND SE BAAT KARNE WALA FUNCTION ---
// Ye function Leader/Follower ko call lagata hai

std::string send_to_backend(std::string hostname, int backend_port, std::string command) {
    int sock = 0;
    struct sockaddr_in serv_addr;
    char buffer[1024] = {0};

    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0) return "ERROR: Socket creation failed\n";

    // --- NEW: Resolve Hostname (leader/follower) to IP ---
    struct hostent *server = gethostbyname(hostname.c_str());
    if (server == NULL) {
        return "ERROR: Could not resolve hostname (" + hostname + ")\n";
    }

    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(backend_port);
    // Copy the resolved IP into the address struct
    bcopy((char *)server->h_addr, (char *)&serv_addr.sin_addr.s_addr, server->h_length);

    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) < 0) {
        return "ERROR: Backend Down (" + hostname + ")\n";
    }

    send(sock, command.c_str(), command.length(), 0);
    read(sock, buffer, 1024);
    close(sock);
    return std::string(buffer);
}
// --- HTTP PARSER & HANDLER ---
void handle_client(int client_socket) {
    char buffer[4096] = {0};
    int valread = read(client_socket, buffer, 4096);
    
    // Check if read failed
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
    std::string target_host = ""; // NEW: Docker service name store karne ke liye
    std::string backend_command = "";

    // URL Parsing
    if (url.find("/set?") == 0) {
        target_port = 8080;
        target_host = "leader"; // Docker service name for Leader
        
        size_t key_pos = url.find("key=");
        size_t val_pos = url.find("&value=");
        
        if (key_pos != std::string::npos && val_pos != std::string::npos) {
            std::string key = url.substr(key_pos + 4, val_pos - (key_pos + 4));
            std::string value = url.substr(val_pos + 7);
            backend_command = "SET " + key + " " + value;
        } else {
            response_body = "Error: Invalid URL format (Use /set?key=...&value=...)";
        }
    } 
    else if (url.find("/get?") == 0) {
        target_port = 8081;
        target_host = "follower"; // Docker service name for Follower
        
        size_t key_pos = url.find("key=");
        if (key_pos != std::string::npos) {
            std::string key = url.substr(key_pos + 4);
            backend_command = "GET " + key;
        } else {
            response_body = "Error: Invalid URL format (Use /get?key=...)";
        }
    }
    else {
        response_body = "Welcome to C++ DB! Use /set or /get";
    }

    // Backend Communication
    if (!backend_command.empty()) {
        // NEW: Ab hum target_host bhi pass kar rahe hain
        std::string db_response = send_to_backend(target_host, target_port, backend_command);
        
        if (!db_response.empty() && db_response.back() == '\n') db_response.pop_back();
        response_body = db_response;
    }

    // HTTP Response construction
    std::string http_response = 
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: " + std::to_string(response_body.length()) + "\r\n"
        "Access-Control-Allow-Origin: *\r\n" // Optional: Browser access ke liye
        "Connection: close\r\n"
        "\r\n" + 
        response_body;

    send(client_socket, http_response.c_str(), http_response.length(), 0);
    close(client_socket);
}

int main() {
    int PORT = 5000; // Load Balancer Port
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    
    sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    bind(server_fd, (struct sockaddr*)&address, sizeof(address));
    listen(server_fd, 3);

    std::cout << "Load Balancer listening on Port " << PORT << "...\n";
    std::cout << "Redirecting WRITES -> 8080, READS -> 8081\n";

    while (true) {
        int addrlen = sizeof(address);
        int new_socket = accept(server_fd, (struct sockaddr*)&address, (socklen_t*)&addrlen);
        
        // Har user ke liye naya thread
        std::thread t1(handle_client, new_socket);
        t1.detach();
    }
    return 0;
}