#pragma once

#include <Resource/DTO.h>
#include <oatpp/web/server/api/ApiController.hpp>
#include <oatpp/core/macro/codegen.hpp>
#include <oatpp/core/macro/component.hpp>
#include <oatpp/web/protocol/http/outgoing/BufferBody.hpp>
#include <RPC/ClientManager.h>
#include <Util/RPCHelpers.h>
#include <cpp-base64/base64.cpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <Version.h>
#include <jwt-cpp/jwt.h>
#include <Util/JWTUtil.hpp>

#include <Cluster/VSDA/VSDAConnectionManager.h>

#include <pwd.h>
#include <unistd.h>


#include OATPP_CODEGEN_BEGIN(ApiController)




#include <Util/AuthStore.hpp>
#include <Util/NeuroglancerSite.hpp>

// Roles that may use the NES and VSDA routes. "admin" may also change other
// users' simulations (NES checks that) and see /Diagnostic/Status.
static bool RoleMayUseNES(const std::string& _Role) {
    return _Role == "admin" || _Role == "user";
}

#define CHECK_JWT_OR_UNAUTHORIZED(request, roleOut, usernameOut) \
    do { \
        auto __queryParams = (request)->getQueryParameters(); \
        auto __authKeyParam = __queryParams.get("AuthKey"); \
        auto __authKeyHeader = (request)->getHeader("AuthKey"); \
        std::string __token; \
        if (__authKeyParam) { \
            __token = __authKeyParam->c_str(); \
        } else if (__authKeyHeader) { \
            __token = __authKeyHeader->c_str(); \
        } else { \
            return createResponse( \
                oatpp::web::protocol::http::Status::CODE_401, \
                "Missing AuthKey (add ?AuthKey= to URL or AuthKey header)" \
            ); \
        } \
        try { \
            auto __decoded = JWTUtil::verifyToken(__token); \
            (roleOut) = JWTUtil::getRole(__decoded); \
            (usernameOut) = JWTUtil::getUsername(__decoded); \
        } catch (const std::exception& e) { \
            OATPP_LOGE("Auth", "Token verification failed: %s", e.what()); \
            return createResponse( \
                oatpp::web::protocol::http::Status::CODE_403, \
                "Invalid/expired token" \
            ); \
        } \
    } while(false)

static std::string addRequestUsernameToRPCBody(const std::string& body, const std::string& username, const std::string& role) {
    nlohmann::json requests;
    try {
        requests = nlohmann::json::parse(body);
        if (!requests.is_array()) {
            return body;
        }
    } catch (const nlohmann::json::exception&) {
        return body;
    }

    for (auto& requestItem : requests) {
        if (!requestItem.is_object()) {
            continue;
        }
        for (auto& item : requestItem.items()) {
            if (item.key() != "ReqID" && item.value().is_object()) {
                item.value()["RequestUsername"] = username;
                item.value()["RequestUserRole"] = role;
            }
        }
    }

    return requests.dump();
}

  
class BrainGenixAPIController : public oatpp::web::server::api::ApiController {
  Server* Server_;
  RPCClientManager* Manager_;
  VSDAConnectionManager* VSDAManager_;
public:
  BrainGenixAPIController(Server* _Server, RPCClientManager* _Manager, VSDAConnectionManager* _VSDAManager, OATPP_COMPONENT(std::shared_ptr<ObjectMapper>, objectMapper))
  : Server_(_Server), Manager_(_Manager), VSDAManager_(_VSDAManager), oatpp::web::server::api::ApiController(objectMapper)
  {}

  // Helper to add CORS headers to responses
  std::shared_ptr<OutgoingResponse> addCORSHeaders(std::shared_ptr<OutgoingResponse> response) {
    response->putHeader("Access-Control-Allow-Origin", "*");
    response->putHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    response->putHeader("Access-Control-Allow-Headers", "Content-Type, Authorization, AuthKey");
    return response;
  }

  // Serves this server's own copy of Neuroglancer (Docs/Neuroglancer.md). Like
  // the datasets it shows, it needs no sign-in.
  std::shared_ptr<OutgoingResponse> serveNeuroglancer(const std::shared_ptr<IncomingRequest>& request) {
    std::string Path = request->getStartingLine().path.std_str();
    Path = Path.substr(0, Path.find('?'));

    // The page's links are relative, so its address must end in "/". Browsers
    // keep the part after "#", which says what to show.
    const std::string Prefix = "/Neuroglancer/";
    if (Path == "/Neuroglancer") {
      auto response = createResponse(Status::CODE_302, "");
      response->putHeader("Location", "Neuroglancer/");
      return response;
    }
    if (Path.compare(0, Prefix.size(), Prefix) != 0) {
      return createResponse(Status::CODE_404, "Not found");
    }
    std::string Name = Path.substr(Prefix.size());
    if (Name.empty()) {
      Name = "index.html";
    }

    const std::string Folder = Server_->Config_ != nullptr ? Server_->Config_->NeuroglancerPath : "";
    if (!NeuroglancerSite::Installed(Folder)) {
      if (Name != "index.html") {
        return createResponse(Status::CODE_404, "Not found");
      }
      auto response = createResponse(Status::CODE_503, NeuroglancerSite::NotInstalledPage());
      response->putHeader("Content-Type", "text/html; charset=utf-8");
      response->putHeader("Cache-Control", "no-store");
      return response;
    }

    std::string Content;
    if (!NeuroglancerSite::ReadFile(Folder, Name, &Content)) {
      return createResponse(Status::CODE_404, "Not found");
    }
    auto response = createResponse(Status::CODE_200, Content);
    response->putHeader("Content-Type", NeuroglancerSite::ContentType(Name));
    response->putHeader("X-Content-Type-Options", "nosniff");
    // Always ask for the pages again, so that a new version is seen at once. The
    // scripts they load have a hash of their content in their names.
    const bool IsPage = Name.size() > 5 && Name.compare(Name.size() - 5, 5, ".html") == 0;
    response->putHeader("Cache-Control", IsPage ? "no-cache" : "public, max-age=86400");
    return response;
  }
public:
  ENDPOINT("GET", "/Neuroglancer", neuroglancerRoot, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
    return serveNeuroglancer(request);
  }

  ENDPOINT("GET", "/Neuroglancer/*", neuroglancer, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
    return serveNeuroglancer(request);
  }

  ENDPOINT("GET", "/", root) {
    auto dto = MessageDto::createShared();
    dto->statusCode = 200;
    dto->message = "TEST! Welcome to the BrainGenix API. For usage, please see our documentation at https://gitlab.braingenix.org/carboncopies/BrainGenix-API";

    return createDtoResponse(Status::CODE_200, dto);
  }

  ENDPOINT("GET", "/Hello", hello) {
    auto dto = MessageDto::createShared();
    dto->statusCode = 200;
    dto->message = "https://www.youtube.com/watch?v=dQw4w9WgXcQ\nGet Rickrolled lol.";

    return createDtoResponse(Status::CODE_200, dto);
  }

  ENDPOINT("POST", "/Auth/GetToken", token,
         BODY_DTO(Object<LoginDTO>, loginDTO)) {
    try {
        // 1. Validate input
        if (!loginDTO->Username || loginDTO->Username == "" || !loginDTO->Password || loginDTO->Password == "") {
            OATPP_LOGE("Auth", "Empty credentials detected");
            return createResponse(
                oatpp::web::protocol::http::Status::CODE_400,
                "Username and password are required"
            );
        }

        // 2. Load user database (shared folder, else users.local.json, else the repository's users.json)
        nlohmann::json users;
        std::string usersSource;
        if (!AuthStore::LoadUsers(users, usersSource)) {
            OATPP_LOGE("Auth", "No usable users file (%s)", usersSource.c_str());
            return createResponse(
                oatpp::web::protocol::http::Status::CODE_500,
                "Service unavailable"
            );
        }

        // 3. Authenticate: the user must exist and the password must match.
        std::string username = loginDTO->Username->c_str();
        std::string password = loginDTO->Password->c_str();

        bool plaintext = false;
        if (!users.contains(username) || !AuthStore::VerifyPassword(users[username], password, plaintext)) {
            OATPP_LOGI("Auth", "Failed login attempt for user '%s'", username.c_str());
            return createResponse(
                oatpp::web::protocol::http::Status::CODE_401,
                "Invalid credentials"
            );
        }
        // Every login is logged, so admins can see who still uses which account.
        OATPP_LOGI("Auth", "Login by user '%s' (role %s)", username.c_str(),
                   users[username].value("role", "user").c_str());
        if (plaintext) {
            OATPP_LOGW("Auth", "User '%s' has a plain-text password in %s; use Tools/ManageUsers.py to store a hash",
                       username.c_str(), usersSource.c_str());
        }

        // 5. Generate token
        std::string role = users[username].value("role", "user");
        std::string jwtToken = JWTUtil::generateToken(username, role);
        //std::cout<<"Token generated successfully :: "<<jwtToken<<std::endl;
        
        // 6. Prepare response
        auto response = TokenDTO::createShared();
        response->StatusCode = 0;
        response->AuthKey = jwtToken.c_str();

        // 7. Also set in header
        auto httpResponse = createDtoResponse(
            oatpp::web::protocol::http::Status::CODE_200,
            response
        );
        // httpResponse->putHeader("Authorization", "Bearer " + jwtToken);
        httpResponse->putHeader("AuthKey", jwtToken);
        return httpResponse;

    } catch (const std::exception& e) {
        OATPP_LOGE("Auth", "Unexpected error: %s", e.what());
        return createResponse(
            oatpp::web::protocol::http::Status::CODE_500,
            "Internal server error"
        );
    }
}
 
ENDPOINT("POST", "/VSDA", vsda, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
    
  std::string userRole;
  std::string username;
  CHECK_JWT_OR_UNAUTHORIZED(request, userRole, username);
  
  if (!RoleMayUseNES(userRole)) {
      OATPP_LOGE("VSDA", "User role '%s' may not use VSDA", userRole.c_str());
      return createResponse(Status::CODE_403, "User role may not use VSDA");
  }

  // Inject authenticated username so NES can place outputs under that user root.
  std::string body = addRequestUsernameToRPCBody(request->readBodyToString(), username, userRole);
  
  std::string UpstreamResponseStr = "";
  
  // Use the helper function similar to NES
  bool UpstreamStatus = VSDAQueryJSON(VSDAManager_, "VSDA", body, &UpstreamResponseStr);
  
  if (!UpstreamStatus) {
      OATPP_LOGE("VSDA", "VSDA upstream status fail");
      return createResponse(Status::CODE_503, "VSDA upstream status fail");
  }

  auto response = createResponse(Status::CODE_200, UpstreamResponseStr);
  response->putHeader("Content-Type", "application/json");
  return response;
}

ENDPOINT("POST", "/NES", nes, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
      
    std::string userRole;
    std::string username;
    CHECK_JWT_OR_UNAUTHORIZED(request, userRole, username);
    
    if (!RoleMayUseNES(userRole)) {
        OATPP_LOGE("NES", "User role '%s' may not use NES", userRole.c_str());
        return createResponse(Status::CODE_403, "User role may not use NES");
    }


    std::string UpstreamResponseStr = "";
    std::string body = addRequestUsernameToRPCBody(request->readBodyToString(), username, userRole);
    bool UpstreamStatus = NESQueryJSON(Server_->GetNESClient(), Server_->IsNESClientHealthy_, "NES", body, &UpstreamResponseStr);
    if (!UpstreamStatus) {
      printf("Upstream status fail\n");  
      return createResponse(Status::CODE_204, "Upstream status fail");
    }

    //printf("%s\n%s\n\n", body.c_str(), UpstreamResponseStr.c_str());

    auto response = createResponse(Status::CODE_200, UpstreamResponseStr);
    response->putHeader("Content-Type", "application/json"); // not sure if this is needed
    return response;
  }

  ENDPOINT("GET", "/Dataset/*", dataset, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
       
    // CHECK_JWT_OR_UNAUTHORIZED(request, userRole);
    
    // if (userRole != "admin") {
    //     return createResponse(Status::CODE_403, "Admin access required");
    // }


    auto tail = request->getPathTail(); // everything after /Dataset/

    // parse path in tail
    std::vector<std::string> segments;
    std::istringstream ss(*tail);
    std::string segment;
    while (std::getline(ss, segment, '/')) {
      if (!segment.empty()) {
        segments.push_back(segment);
      }
    }

    std::string FullPath = "NeuroglancerDatasets/";

    // could do this with a loop and check size beforehand
    switch (segments.size()) {
      case 2:
        // Path/Level
        FullPath += segments[0] + "/" + segments[1];
        break;
      case 3:
        // Path/Level/File
        FullPath += segments[0] + "/" + segments[1] + "/" + segments[2];
        break;
      case 4:
        // Path/Level/Level2/File
        FullPath += segments[0] + "/" + segments[1] + "/" + segments[2] + "/" + segments[3];
        break;
      default:
        return createResponse(Status::CODE_404, "Invalid path");
    }
    std::string Result;
    try {
      Result = GetFile(Manager_, FullPath);

      if (Result.empty()) {
        return addCORSHeaders(createResponse(Status::CODE_404, "No file found. Path: " + FullPath));
      }
    } catch(std::exception& e) {
      std::cout << e.what() << '\n';
      return addCORSHeaders(createResponse(Status::CODE_404, "Invalid path"));
    }
    auto DecodedString = base64_decode(Result, false);
    auto response = createResponse(Status::CODE_200, DecodedString);

    // not sure if we need to do all of this manually
    response->putHeader("Content-Type", "application/octet-stream");


    return addCORSHeaders(response);
  }

  ENDPOINT("GET", "/Diagnostic/Version", version) {
    nlohmann::json Response;
    Response["StatusCode"] = 0;
    Response["Version"] = VERSION;
    Response["NESAPIVersion"] = NES_API_VERSION;
    std::string NESAPIChecksum, NESAPIManifest;
    Server_->GetNESAPIInfo(&NESAPIChecksum, &NESAPIManifest);
    Response["APIChecksum"] = NESAPIChecksum;
    Response["APIManifest"] = nlohmann::json::parse(
        NESAPIManifest.empty() ? "[]" : NESAPIManifest
    );
    auto response = createResponse(Status::CODE_200, Response.dump());
    response->putHeader("Content-Type", "application/json");
    return addCORSHeaders(response);
  }

  ENDPOINT("GET", "/Diagnostic/Status", status, 
         REQUEST(std::shared_ptr<IncomingRequest>, request)) {
    
    
    // 1. Validate JWT and extract role (local: requests run on many threads)
    std::string userRole;
    std::string username;
    CHECK_JWT_OR_UNAUTHORIZED(request, userRole, username);

    // 3. Role-based authorization check
    if (userRole != "admin") {
        return createResponse(
            oatpp::web::protocol::http::Status::CODE_403, 
            "Unauthorized: Admin access required"
        );
    }


    std::string OverallState = "";
    int SystemState = 3;
    if (Server_->APIState == SERVICE_HEALTHY){
      OverallState = "Healthy";
      SystemState = 0;
    } else if (Server_->APIState == SERVICE_FAILED) {
      OverallState = "Failed";
      SystemState = 2;
    } else {
      OverallState = "Degraded";
      SystemState = 1;
    }

    // Build JSON Response
    nlohmann::json Response;
    Response["StatusCode"] = 0;
    Response["SystemState"] = OverallState;
    Response["ServiceStateNES"] = (int)Server_->NESState;
    Response["ServiceStateEVM"] = (int)Server_->EVMState;
    Response["ServiceStateAPI"] = SystemState;
    Response["ServiceStateAPIDB"] = 3; // not yet configured
    Response["ServiceStateERS"] = 3; // not yet configured
    Response["ServiceStateSTS"] = 3; // not yet configured

    // Return Response String As JSON
    std::string Body = Response.dump();

    auto response = createResponse(Status::CODE_200, Body);
    response->putHeader("Content-Type", "application/json");
    response->putHeader("Access-Control-Allow-Origin", "*");
    return response;
  }

  // Who runs this API process, where, since when, and which NES/EVM it talks to.
  // Used by the BrainGenix Manager UI to tell several running API servers apart.
  // Open to every role that may use NES: it shows no user data.
  ENDPOINT("GET", "/Diagnostic/ServerInfo", serverinfo,
         REQUEST(std::shared_ptr<IncomingRequest>, request)) {

    std::string role;
    std::string username;
    CHECK_JWT_OR_UNAUTHORIZED(request, role, username);
    if (!RoleMayUseNES(role)) {
        return createResponse(Status::CODE_403, "User role may not see server information");
    }

    char HostBuffer[256] = {0};
    std::string Hostname = gethostname(HostBuffer, sizeof(HostBuffer) - 1) == 0 ? HostBuffer : "unknown";
    struct passwd* PasswdEntry = getpwuid(geteuid());
    std::string ProcessOwner = (PasswdEntry && PasswdEntry->pw_name) ? PasswdEntry->pw_name : std::to_string(geteuid());
    auto Now = std::chrono::system_clock::now();

    std::string SystemState = Server_->APIState == SERVICE_HEALTHY ? "Healthy"
                            : Server_->APIState == SERVICE_FAILED ? "Failed" : "Degraded";

    nlohmann::json Response;
    Response["StatusCode"] = 0;
    Response["Service"] = "API";
    Response["Version"] = VERSION;
    Response["NESAPIVersion"] = NES_API_VERSION;
    Response["Hostname"] = Hostname;
    Response["PID"] = (int64_t)getpid();
    Response["ProcessOwner"] = ProcessOwner;
    Response["StartedAt"] = std::chrono::duration_cast<std::chrono::seconds>(Server_->StartedAt.time_since_epoch()).count();
    Response["Uptime_s"] = std::chrono::duration_cast<std::chrono::seconds>(Now - Server_->StartedAt).count();
    Response["TotalQueries"] = (int)Server_->TotalQueries;
    Response["SystemState"] = SystemState;
    Response["Caller"] = {{"Username", username}, {"Role", role}};

    nlohmann::json Upstreams;
    Upstreams["NES"]["State"] = (int)Server_->NESState;
    Upstreams["EVM"]["State"] = (int)Server_->EVMState;
    if (Server_->Config_ != nullptr) {
        const Config* Cfg = Server_->Config_;
        Response["BindHost"] = Cfg->Host;
        Response["Port"] = Cfg->PortNumber;
        Upstreams["NES"]["Host"] = Cfg->NESHost;
        Upstreams["NES"]["Port"] = Cfg->NESPortNumber;
        Upstreams["NES"]["Timeout_ms"] = Cfg->NESTimeout_ms;
        Upstreams["EVM"]["Host"] = Cfg->EVMHost;
        Upstreams["EVM"]["Port"] = Cfg->EVMPortNumber;
        Upstreams["EVM"]["Timeout_ms"] = Cfg->EVMTimeout_ms;
    }
    Upstreams["VSDA"]["HasLeader"] = VSDAManager_ != nullptr && VSDAManager_->HasVSDALeader();
    Response["Upstreams"] = Upstreams;

    auto response = createResponse(Status::CODE_200, Response.dump());
    response->putHeader("Content-Type", "application/json");
    return response;
  }

  // Also Expose "/.well-known/acme-challenge" for Let's Encrypt to verify from
  ENDPOINT("GET", "/.well-known/acme-challenge/*",  // THIS IS BAD, WE DONT STRIP THINGS, CAUSE IM LAZY!!! FIXME!-This still might be bad - we do strip out '..' but still could be bad.
     acme, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
    std::string Filename = "/" + request->getPathTail();
    
    // Strip Potentially Dangerous '..'
    std::string Pattern = "..";
    std::string::size_type i = Filename.find(Pattern);
    while (i != std::string::npos) {
      std::cout << "Detected '..' In Filename, It's Possible That Someone Is Trying To Do Something Nasty\n";
      Filename.erase(i, Pattern.length());
      i = Filename.find(Pattern, i);
    }

    std::string FinalFilename = "/.well-known/acme-challenge" + Filename;
    std::cout << "[INFO] User Requested File From " << FinalFilename << std::endl;
    std::ifstream Filestream(FinalFilename, std::ifstream::in);
    
    if (Filestream.is_open()) {
      std::string Body = std::string(std::istreambuf_iterator<char>(Filestream), std::istreambuf_iterator<char>());
      
      auto response = createResponse(Status::CODE_200, Body);
      response->putHeader("Content-Type", "text/plain");

      response->putHeader("Access-Control-Allow-Origin", "*");
      return response;
    } else {
      return createResponse(Status::CODE_404, "Not found");;
    }
  }

};

#include OATPP_CODEGEN_END(ApiController) ///< End Codegen
