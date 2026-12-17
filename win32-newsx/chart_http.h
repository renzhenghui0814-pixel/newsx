#pragma once
#include <windows.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.data.json.h>
#include <string>

namespace market {
namespace chartapi {
using namespace Microsoft::WRL;
using namespace Microsoft::WRL::Wrappers;
using namespace ABI::Windows::Data::Json;
typedef ComPtr<IJsonObject> Object;
typedef ComPtr<IJsonArray> Array;
int today();
int dateOf(const std::wstring& text);
Object child(const Object& obj,PCWSTR key);
Array rows(const Object& obj,PCWSTR key);
std::wstring text(const Object& obj,PCWSTR key);
double number(const Object& obj,PCWSTR key);
bool parseJson(const std::string& body,Object& root);
bool download(PCWSTR host,PCWSTR path,PCWSTR referer,HANDLE stop,Object& root,DWORD* failure=NULL,std::string* raw=NULL,
              PCWSTR headers=NULL,const char* form=NULL);
}
}