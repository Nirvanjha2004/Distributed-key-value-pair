#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>  // NEW: inet_pton ke liye
#include <unistd.h>
#include <cstring>
#include <map>
#include <sstream>
#include <vector>
#include <thread>
#include <chrono>
#include <mutex>
#include <netdb.h>
#include <fstream>

// Global Variables
std::map<std::string, std::string> kv_store;
std::mutex kv_lock;
int PORT = 8080; // Default Port

// --- NEW: Filename ab port par depend karega ---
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

// --- NEW FUNCTION: Leader se Follower ko bhejna ---
void forward_to_follower(std::string key, std::string value) {
    // Sirf Leader (8080) hi forward karega
    if (PORT != 8080) return; 

    int sock = 0;
    struct sockaddr_in serv_addr;
    
    // 1. DNS Resolution: "follower" name ko IP mein convert karo
    struct hostent *server = gethostbyname("follower");
    if (server == NULL) {
        std::cerr << "Replication Error: Could not resolve hostname 'follower'\n";
        return;
    }

    if ((sock = socket(AF_INET, SOCK_STREAM, 0)) < 0) return;

    serv_addr.sin_family = AF_INET;
    serv_addr.sin_port = htons(8081); // Follower port
    
    // 2. IP address copy karo resolved data se
    bcopy((char *)server->h_addr, (char *)&serv_addr.sin_addr.s_addr, server->h_length);

    // 3. Connect aur Data Send karo
    // Timeout set karna achhi practice hai taaki Leader hang na ho
    struct timeval tv;
    tv.tv_sec = 1; 
    tv.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof tv);

    if (connect(sock, (struct sockaddr *)&serv_addr, sizeof(serv_addr)) >= 0) {
        std::string command = "SET " + key + " " + value;
        send(sock, command.c_str(), command.length(), 0);
        std::cout << "Successfully replicated " << key << " to follower.\n";
    } else {
        std::cerr << "Replication Error: Connection to follower failed.\n";
    }
    close(sock);
}

void handle_client(int client_socket) {
    while (true) {
        char buffer[1024] = {0};
        int valread = read(client_socket, buffer, 1024);
        if (valread <= 0) break;

        std::string raw_input(buffer);
        // Clean up string (windows newline fix)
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
                    
                    // --- NEW: Agar main Leader hu, to Follower ko batao ---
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
    // --- NEW: Command line se Port lo ---
    if (argc > 1) {
        PORT = atoi(argv[1]);
    }

    load_data(); // Apni file (db_8080.txt ya db_8081.txt) load karo

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) return -1;

    sockaddr_in address;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT); // Dynamic Port

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
        std::cerr << "Bind failed! Port " << PORT << " shayad busy hai.\n";
        return -1;
    }

    listen(server_fd, 3);
    std::cout << "Server listening on Port " << PORT << " (File: data/db_" << PORT << ".txt)...\n";

    while (true) {
        int addrlen = sizeof(address);
        int new_socket = accept(server_fd, (struct sockaddr*)&address, (socklen_t*)&addrlen);
        if (new_socket < 0) continue;
        std::thread t1(handle_client, new_socket);
        t1.detach();
    }
    return 0;
}