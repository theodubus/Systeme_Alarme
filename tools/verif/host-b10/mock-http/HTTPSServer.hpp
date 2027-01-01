#pragma once
// Ce que le projet emploie de fhessel/esp32_https_server : les routes enregistrées, appelées sans réseau ni TLS par
// serveur.cpp. Une route inconnue pour sa méthode va à la route par défaut
#include <Arduino.h>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
struct IPAddress {
  uint8_t b[4];
  uint8_t operator[](int i) const { return b[i]; }
  operator uint32_t() const { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
  String toString() const { return std::to_string(b[0]) + "." + std::to_string(b[1]) + "." + std::to_string(b[2]) + "." + std::to_string(b[3]); }
};
namespace httpsserver {
struct HTTPHeaders {
  std::map<std::string, std::string> all;
  std::string getValue(const std::string& n) { auto i = all.find(n); return i == all.end() ? "" : i->second; }
};
struct ResourceParameters {
  std::map<std::string, std::string> query;
  bool getQueryParameter(const std::string& n, std::string& v) { auto i = query.find(n); if (i == query.end()) return false; v = i->second; return true; }
};
struct HTTPRequest {
  IPAddress ip{{192, 168, 1, 20}}; HTTPHeaders headers; ResourceParameters params;
  IPAddress getClientIP() { return ip; }
  HTTPHeaders* getHTTPHeaders() { return &headers; }
  std::string getHeader(const std::string& n) { return headers.getValue(n); }
  ResourceParameters* getParams() { return &params; }
};
struct HTTPResponse {
  int status = 200; std::string body; std::map<std::string, std::string> headers;
  void setStatusCode(int s) { status = s; }
  void setHeader(const std::string& n, const std::string& v) { headers[n] = v; }
  void print(const char* s) { body += s; }
};
struct ResourceNode {
  std::string path, method; std::function<void(HTTPRequest*, HTTPResponse*)> run;
  ResourceNode(const std::string& p, const std::string& m, std::function<void(HTTPRequest*, HTTPResponse*)> f) : path(p), method(m), run(f) {}
};
struct SSLCert { SSLCert(unsigned char*, uint16_t, unsigned char*, uint16_t) {} };
struct HTTPSServer {
  static HTTPSServer*& last() { static HTTPSServer* s = nullptr; return s; }  // celui que setupServer() a créé
  std::vector<ResourceNode*> nodes; ResourceNode* fallback = nullptr; bool started = false;
  HTTPSServer(SSLCert*, uint16_t, uint8_t) { last() = this; }
  void registerNode(ResourceNode* n) { nodes.push_back(n); }
  void setDefaultNode(ResourceNode* n) { fallback = n; }
  void start() { started = true; }
  void loop() {}
  HTTPResponse call(const std::string& method, const std::string& path, HTTPRequest req) {
    HTTPResponse res; ResourceNode* node = fallback;
    for (auto* n : nodes) if (n->path == path && n->method == method) node = n;
    node->run(&req, &res); return res;
  }
};
}
