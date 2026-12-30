FROM debian:trixie-slim AS base

FROM base AS build
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        g++-mingw-w64-i686-win32 \
        g++-mingw-w64-x86-64-win32 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY RBHook.cpp RBTray.cpp RBTray.h RBTray.rc RBTray.ico resource.h LICENSE.txt ./

RUN set -eu; \
    for arch in x86 x64; do \
        case "$arch" in \
            x86) target=i686-w64-mingw32 ;; \
            x64) target=x86_64-w64-mingw32 ;; \
        esac; \
        output="/out/$arch"; \
        mkdir -p "$output"; \
        "$target-g++-win32" -O2 -DNDEBUG -DUNICODE -D_UNICODE -DRBHOOK_EXPORTS \
            -shared -static RBHook.cpp -o "$output/RBHook.dll" \
            -Wl,--out-implib,"$arch-librbhook.a" -luser32; \
        "$target-windres" RBTray.rc -O coff -o "$arch-resource.o"; \
        "$target-g++-win32" -O2 -DNDEBUG -DUNICODE -D_UNICODE \
            -mwindows -static RBTray.cpp "$arch-resource.o" "$arch-librbhook.a" \
            -o "$output/RBTray.exe" -lshell32 -luser32; \
        cp LICENSE.txt "$output/"; \
    done

FROM base AS artifacts
COPY --from=build /out/ /out/
