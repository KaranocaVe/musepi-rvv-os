FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        bc \
        bison \
        build-essential \
        ca-certificates \
        device-tree-compiler \
        flex \
        gcc-riscv64-linux-gnu \
        git \
        libssl-dev \
        make \
        python3 \
        python3-dev \
        python3-pyelftools \
        swig \
        u-boot-tools \
        xxd && \
    rm -rf /var/lib/apt/lists/*
