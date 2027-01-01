#!/bin/bash
# Compile le vrai serveur web (lib/HttpServer) avec serveur.cpp, sans réseau ni TLS : serveur.sh <programme à écrire> [options de g++].
# Depuis une copie, hors de lib/HttpServer : les vrais mots de passe et le vrai certificat de cet ordinateur y passeraient devant.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../../.." && pwd); SORTIE=$1; shift
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp "$REPO"/lib/HttpServer/{HttpServer.cpp,HttpServer.h,page.h} "$T"
g++ -std=gnu++17 -Wall -Wextra -Wno-unused-parameter "$@" -I "$HERE/mock" -I "$HERE/mock-http" -I "$T" -I "$REPO/lib/Alarm" -I "$REPO/lib/TimeManager" \
  -I "$REPO/lib/SDManager" -I "$REPO/lib/WebAccess" "$HERE/serveur.cpp" "$T/HttpServer.cpp" "$REPO"/lib/{Alarm,SDManager,TimeManager,WebAccess}/*.cpp -o "$SORTIE"
