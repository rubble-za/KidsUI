# Build and test environment for KidsUI, for example on the NAS. The project folder is mounted, not copied.
FROM ubuntu:24.04
COPY upstream.env /setup/upstream.env
COPY tools/setup-ubuntu.sh /setup/tools/setup-ubuntu.sh
RUN bash /setup/tools/setup-ubuntu.sh all && rm -rf /var/lib/apt/lists/*
# the mounted folder belongs to someone else than root, which git refuses by default
RUN git config --system --add safe.directory '*'
WORKDIR /kidsui
CMD ["bash"]
