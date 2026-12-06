# Pinned toolchain: exact official GCC 14.2.0 Debian Bookworm image, zero runtime network calls.
FROM gcc:14.2.0-bookworm
WORKDIR /app
COPY CMakeLists.txt Makefile ./
COPY src ./src
COPY tests ./tests
COPY bench ./bench
COPY data ./data
ENV CXX=g++
CMD ["make", "run"]
