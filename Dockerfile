# Use a lightweight build image with GCC and Make
FROM gcc:latest

# Create app directory
WORKDIR /usr/src/app

# Copy the entire project
COPY . .

# Create the bin and data directory (needed for your code)
RUN mkdir -p bin data

# Build the project using your Makefile
RUN make

# Expose the ports (LB: 5000, Leader: 8080, Follower: 8081)
EXPOSE 5000 8080 8081

# The command to run is handled by docker-compose