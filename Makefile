CXX      = g++
CXXFLAGS = -std=c++17 -pthread -O3
SRCDIR   = src
BINDIR   = bin

all: $(BINDIR)/myserver $(BINDIR)/mylb

# server.cpp  ->  bin/myserver  (Leader/Follower multi-port server)
$(BINDIR)/myserver: $(SRCDIR)/server.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

# lb.cpp  ->  bin/mylb  (Load Balancer)
$(BINDIR)/mylb: $(SRCDIR)/lb.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

clean:
	rm -f $(BINDIR)/myserver $(BINDIR)/mylb
