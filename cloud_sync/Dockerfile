FROM debian:trixie-slim AS validator
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates cmake g++ ninja-build qt6-base-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY src ./src
COPY tools/validate_project.cpp ./tools/
RUN cmake -S . -B /build -G Ninja -DLINGYA_VALIDATOR_ONLY=ON -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --target lingya_sync_check --parallel 2

FROM python:3.13-slim-trixie AS runtime
RUN apt-get update && apt-get install -y --no-install-recommends libqt6gui6 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --no-create-home --uid 10001 lingya
WORKDIR /opt/lingya
COPY cloud_sync/requirements.txt ./requirements.txt
RUN pip install --no-cache-dir -r requirements.txt
COPY --from=validator /build/lingya_sync_check /usr/local/bin/lingya_sync_check
COPY cloud_sync/api.py cloud_sync/auth.py cloud_sync/config.py cloud_sync/migrate.py cloud_sync/store.py ./cloud_sync/
COPY cloud_sync/migrations/*.sql ./cloud_sync/migrations/
ENV PROJECT_CHECKER=/usr/local/bin/lingya_sync_check PYTHONDONTWRITEBYTECODE=1
USER 10001
EXPOSE 8000
CMD ["uvicorn", "cloud_sync.api:create_app", "--factory", "--host", "0.0.0.0", "--port", "8000", "--workers", "1", "--limit-concurrency", "12"]
