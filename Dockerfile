# Stage 1: Build salad-agent (Linux C++20)
FROM ubuntu:22.04 AS builder

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    cmake \
    git \
    ca-certificates \
    libssl-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY CMakeLists.txt ./
COPY src ./src

RUN cmake -B /build \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_UI=OFF \
    -DBUILD_AGENT=ON \
    -DBUILD_TESTS=OFF \
    && cmake --build /build --target salad-agent -j"$(nproc)"

# Stage 2: Runtime image based on ForgeMiner
FROM hashraptor/forge:latest

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    libssl3 \
    && rm -rf /var/lib/apt/lists/* || true

COPY --from=builder /build/salad-agent /usr/local/bin/salad-agent
RUN chmod +x /usr/local/bin/salad-agent

ENTRYPOINT ["/usr/local/bin/salad-agent"]
