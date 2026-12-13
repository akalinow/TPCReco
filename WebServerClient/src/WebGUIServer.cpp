#include <cctype>
#include <stdexcept>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>

#include <crow.h>

#include "TPCReco/WebGUIController.h"
#include "TPCReco/WebGUIServer.h"

namespace fs = std::filesystem;

struct WebGUIServer::Impl {

  Impl(WebGUIController & aController, const std::string & documentRoot,
       const std::string & resourcesPath, const std::string & accessToken,
       const std::string & urlPrefix):
    controller(aController), docRoot(documentRoot), resources(resourcesPath), token(accessToken),
    prefix(normalisePrefix(urlPrefix)) {}

  WebGUIController & controller;
  fs::path docRoot, resources;
  std::string token;
  std::time_t tokenExpiry{0}; ///< 0: the token does not expire
  std::string prefix; ///< URL path prefix: "" or e.g. "/tpcgui" (no trailing slash)
  crow::SimpleApp app;

  std::mutex controllerMutex;
  std::mutex connectionsMutex;
  std::set<crow::websocket::connection*> connections;

  void setupRoutes();
  bool hasTokenParameter(const crow::request & req) const;
  bool isTokenExpired() const { return tokenExpiry && std::time(nullptr)>=tokenExpiry; }
  /// cookie path: the URL prefix (web.urlPrefix, or X-Forwarded-Prefix set by a reverse proxy), else /
  std::string cookiePath(const crow::request & req) const;
  /// "" or "/a/b": leading slash, no trailing slash; throws for characters not allowed in a path
  static std::string normalisePrefix(std::string aPrefix);
  bool isAuthorized(const crow::request & req) const;
  void notifyClients();
  crow::response serveFile(const fs::path & dir, const std::string & name) const;
};
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
WebGUIServer::WebGUIServer(WebGUIController & aController, const std::string & documentRoot,
                           const std::string & resourcesPath, const std::string & accessToken,
                           const std::string & urlPrefix):
  myImpl(std::make_unique<Impl>(aController, documentRoot, resourcesPath, accessToken, urlPrefix)) {

  myImpl->setupRoutes();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
WebGUIServer::~WebGUIServer() = default;
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void WebGUIServer::setAccessTokenExpiry(const std::string & localTime){

  if(localTime.empty()){ myImpl->tokenExpiry = 0; return; }
  std::string aText = localTime;
  if(aText.size()>10 && aText[10]==' ') aText[10] = 'T';
  if(aText.size()==10) aText += "T00:00";
  std::tm aTime{};
  std::istringstream aStream(aText);
  aStream>>std::get_time(&aTime, "%Y-%m-%dT%H:%M");
  if(aStream.fail() || aStream.peek()!=std::char_traits<char>::eof()){
    throw std::invalid_argument("web.accessTokenValidUntil: expected YYYY-MM-DDTHH:MM (local time), got "+localTime);
  }
  aTime.tm_isdst = -1; // local time, DST from the date
  myImpl->tokenExpiry = std::mktime(&aTime);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void WebGUIServer::run(const std::string & address, int port){

  if(!fs::is_regular_file(myImpl->docRoot/"index.html")){
    std::cerr<<"WebGUIServer: no index.html in the web client directory "
             <<myImpl->docRoot<<". Set web.documentRoot."<<std::endl;
    return;
  }
  std::string host = address;
  if(address=="0.0.0.0" || address=="::"){ // all interfaces: show the machine name
    char hostName[256] = {0};
    host = gethostname(hostName, sizeof(hostName)-1)==0 && hostName[0] ? hostName : "localhost";
  }
  std::string url = "http://"+host+":"+std::to_string(port)+myImpl->prefix+"/";
  if(myImpl->token.size()) url += "?token="+myImpl->token;
  std::cout<<"tpcWebGUI: open "<<url<<" in a web browser."<<std::endl;
  if(myImpl->token.size()){
    std::cout<<"tpcWebGUI: the URL contains the access token: share it only with people allowed to use the GUI."<<std::endl;
    if(myImpl->tokenExpiry){
      char aText[64];
      std::strftime(aText, sizeof(aText), "%Y-%m-%d %H:%M %Z", std::localtime(&myImpl->tokenExpiry));
      std::cout<<"tpcWebGUI: the access token is valid until "<<aText
               <<(myImpl->isTokenExpired() ? " (ALREADY EXPIRED)" : "")<<"."<<std::endl;
    }
  }
  myImpl->app.bindaddr(address).port(port).concurrency(4).loglevel(crow::LogLevel::Warning).run();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void WebGUIServer::loadOnlineFiles(const std::string & fileList){

  {
    std::lock_guard<std::mutex> lock(myImpl->controllerMutex);
    myImpl->controller.loadOnlineFiles(fileList);
  }
  myImpl->notifyClients();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void WebGUIServer::Impl::notifyClients(){

  std::lock_guard<std::mutex> lock(connectionsMutex);
  for(auto aConnection: connections) aConnection->send_text("update");
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string WebGUIServer::Impl::normalisePrefix(std::string aPrefix){

  while(aPrefix.size() && aPrefix.back()=='/') aPrefix.pop_back();
  if(aPrefix.empty()) return aPrefix;
  if(aPrefix.front()!='/') aPrefix = "/"+aPrefix;
  for(char c: aPrefix){
    if(!std::isalnum(static_cast<unsigned char>(c)) && std::string("/-_.").find(c)==std::string::npos){
      throw std::invalid_argument("web.urlPrefix: character not allowed in "+aPrefix);
    }
  }
  return aPrefix;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string WebGUIServer::Impl::cookiePath(const crow::request & req) const {

  if(prefix.size()) return prefix+"/";
  // a reverse proxy removing the prefix, e.g. ingress-nginx with rewrite-target, may send it here
  try {
    std::string forwarded = normalisePrefix(req.get_header_value("X-Forwarded-Prefix"));
    return forwarded+"/";
  }
  catch(const std::invalid_argument &){ return "/"; }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool WebGUIServer::Impl::hasTokenParameter(const crow::request & req) const {

  const char *value = req.url_params.get("token");
  return value && token==value;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool WebGUIServer::Impl::isAuthorized(const crow::request & req) const {

  if(token.empty()) return true;
  if(isTokenExpired()) return false;
  if(hasTokenParameter(req)) return true;
  const std::string & cookies = req.get_header_value("Cookie");
  const std::string name = "tpcwebgui_token=";
  for(size_t pos = cookies.find(name); pos!=std::string::npos; pos = cookies.find(name, pos+1)){
    if(pos>0 && cookies[pos-1]!=' ' && cookies[pos-1]!=';') continue;
    size_t start = pos+name.size();
    size_t end = cookies.find(';', start);
    if(cookies.substr(start, end==std::string::npos ? std::string::npos : end-start)==token) return true;
  }
  return false;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
crow::response WebGUIServer::Impl::serveFile(const fs::path & dir, const std::string & name) const {

  // only plain file names below dir
  if(name.empty() || name.find("..")!=std::string::npos || name.find('/')!=std::string::npos){
    return crow::response(404);
  }
  fs::path aPath = dir/name;
  if(!fs::is_regular_file(aPath)) return crow::response(404);
  crow::response aResponse;
  aResponse.set_static_file_info_unsafe(aPath.string());
  return aResponse;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void WebGUIServer::Impl::setupRoutes(){

  const auto denied = [this](){
    if(isTokenExpired()) return crow::response(401, "Access token expired: ask for a new tpcWebGUI URL.");
    return crow::response(401, "Access token required: open the URL printed by tpcWebGUI at start-up.");
  };

  // all routes under the URL prefix (web.urlPrefix), e.g. /tpcgui/api/view
  const auto route = [this](const std::string & path) -> crow::DynamicRule & {
    return app.route_dynamic(prefix+path);
  };
  // (Crow redirects <prefix> to <prefix>/, needed by the relative URLs of the page)
  route("/")([this, denied](const crow::request & req){
    if(!isAuthorized(req)) return denied();
    crow::response aResponse = serveFile(docRoot, "index.html");
    if(token.size() && hasTokenParameter(req)){
      // the browser sends the token with all further requests, including the WebSocket
      std::string maxAge = tokenExpiry ? "; Max-Age="+std::to_string(tokenExpiry-std::time(nullptr)) : "";
      aResponse.add_header("Set-Cookie", "tpcwebgui_token="+token+"; Path="+cookiePath(req)+maxAge+"; HttpOnly; SameSite=Strict");
    }
    aResponse.add_header("Cache-Control", "no-store");
    return aResponse;
  });

  route("/static/<string>")([this, denied](const crow::request & req, std::string name){
    if(!isAuthorized(req)) return denied();
    return serveFile(docRoot, name);
  });

  route("/logo/<string>")([this, denied](const crow::request & req, std::string name){
    if(!isAuthorized(req)) return denied();
    if(name!="FUW_znak.png" && name!="ELITEPC_znak.png") return crow::response(404);
    return serveFile(resources, name);
  });

  route("/api/status")([this, denied](const crow::request & req){
    if(!isAuthorized(req)) return denied();
    std::lock_guard<std::mutex> lock(controllerMutex);
    return crow::response(controller.getStatus());
  });

  route("/api/view")([this, denied](const crow::request & req){
    if(!isAuthorized(req)) return denied();
    // heatmaps the browser already has: their keys, comma separated (?known=...)
    std::set<std::string> known;
    if(const char * value = req.url_params.get("known")){
      std::stringstream aStream(value);
      std::string item;
      while(std::getline(aStream, item, ',')) if(!item.empty()) known.insert(item);
    }
    std::lock_guard<std::mutex> lock(controllerMutex);
    return crow::response(controller.getView(known));
  });

  route("/api/datasets")([this, denied](const crow::request & req){
    if(!isAuthorized(req)) return denied();
    std::lock_guard<std::mutex> lock(controllerMutex);
    return crow::response(controller.listDataSets());
  });

  route("/api/command").methods(crow::HTTPMethod::Post)([this, denied](const crow::request & req){
    if(!isAuthorized(req)) return denied();
    crow::json::wvalue reply;
    auto command = crow::json::load(req.body);
    if(!command || !command.has("cmd")){
      reply["ok"] = false;
      reply["error"] = "Malformed command.";
      return crow::response(400, reply);
    }
    if(std::string(command["cmd"].s())=="exit"){
      std::cout<<"tpcWebGUI: Exit requested from the browser."<<std::endl;
      reply["ok"] = true;
      // stop after the reply has been sent; run() returns and the output file is closed
      std::thread([this](){
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        app.stop();
      }).detach();
      return crow::response(reply);
    }
    std::string error;
    {
      std::lock_guard<std::mutex> lock(controllerMutex);
      try {
        error = controller.execute(command);
      }
      catch(const std::exception & e){
        error = std::string("Command failed: ")+e.what();
      }
      reply["ok"] = error.empty();
      reply["error"] = error;
      std::set<std::string> known; // heatmaps the browser already has (command field "known": [keys])
      if(command.has("known") && command["known"].t()==crow::json::type::List){
        for(const auto & item: command["known"]) known.insert(item.s());
      }
      reply["view"] = controller.getView(known);
    }
    if(error.empty()) notifyClients(); // keep other browsers in sync
    return crow::response(reply);
  });

  app.route_dynamic(prefix+"/ws").websocket<crow::SimpleApp>(&app)
    .onaccept([this](const crow::request & req, void **){ return isAuthorized(req); })
    .onopen([this](crow::websocket::connection & conn){
      std::lock_guard<std::mutex> lock(connectionsMutex);
      connections.insert(&conn);
    })
    .onclose([this](crow::websocket::connection & conn, const std::string &, uint16_t){
      std::lock_guard<std::mutex> lock(connectionsMutex);
      connections.erase(&conn);
    })
    .onmessage([](crow::websocket::connection &, const std::string &, bool){});
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
