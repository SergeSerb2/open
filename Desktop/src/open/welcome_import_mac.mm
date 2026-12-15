#include "open/welcome_import.h"

#import <Foundation/Foundation.h>

#include "base/apple/foundation_util.h"
#include "base/strings/sys_string_conversions.h"

namespace open_desktop {
namespace {
base::ListValue SafariChildren(NSArray* children, int depth) {
  base::ListValue result;
  for (NSDictionary* child in children) {
    if (child[@"Children"] && depth < 32) {
      result.Append(
          base::DictValue()
              .Set("title", base::SysNSStringToUTF8(child[@"Title"]))
              .Set("children", SafariChildren(child[@"Children"], depth + 1)));
    } else if (child[@"URLString"]) {
      result.Append(
          base::DictValue()
              .Set("title",
                   base::SysNSStringToUTF8(child[@"URIDictionary"][@"title"]))
              .Set("url", base::SysNSStringToUTF8(child[@"URLString"])));
    }
  }
  return result;
}
}  // namespace
std::optional<base::ListValue> ReadSafariBookmarks(const base::FilePath& path) {
  NSDictionary* bookmarks = [NSDictionary
      dictionaryWithContentsOfURL:base::apple::FilePathToNSURL(path)
                            error:nil];
  if (!bookmarks[@"Children"])
    return std::nullopt;
  return SafariChildren(bookmarks[@"Children"], 0);
}
}  // namespace open_desktop
