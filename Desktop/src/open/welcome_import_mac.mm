#include "open/welcome_import.h"

#import <Foundation/Foundation.h>

#include "base/apple/foundation_util.h"
#include "base/files/file_util.h"
#include "base/strings/sys_string_conversions.h"
#include "open/sidebar_import.h"

namespace open_desktop {
namespace {
using base::apple::ObjCCast;

std::optional<base::ListValue> SafariChildren(NSArray* children,
                                              int depth,
                                              size_t& remaining) {
  if (!children || children.count > remaining)
    return std::nullopt;
  remaining -= children.count;
  base::ListValue result;
  for (id item in children) {
    NSDictionary* child = ObjCCast<NSDictionary>(item);
    if (!child)
      return std::nullopt;
    if (child[@"Children"]) {
      NSString* title = ObjCCast<NSString>(child[@"Title"]);
      if (!title || depth >= 32 || child[@"URLString"])
        return std::nullopt;
      auto nested = SafariChildren(ObjCCast<NSArray>(child[@"Children"]),
                                   depth + 1, remaining);
      if (!nested)
        return std::nullopt;
      result.Append(base::DictValue()
                        .Set("title", base::SysNSStringToUTF8(title))
                        .Set("children", std::move(*nested)));
    } else {
      NSDictionary* uri = ObjCCast<NSDictionary>(child[@"URIDictionary"]);
      NSString* title = ObjCCast<NSString>(uri[@"title"]);
      NSString* url = ObjCCast<NSString>(child[@"URLString"]);
      if (!title || !url || !GURL(base::SysNSStringToUTF8(url)).is_valid())
        return std::nullopt;
      result.Append(base::DictValue()
                        .Set("title", base::SysNSStringToUTF8(title))
                        .Set("url", base::SysNSStringToUTF8(url)));
    }
  }
  return result;
}
}  // namespace

std::optional<base::ListValue> ReadSafariBookmarks(const base::FilePath& path) {
  std::string bytes;
  if (!base::ReadFileToStringWithMaxSize(path, &bytes, kMaxImportBytes))
    return std::nullopt;
  NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
  NSDictionary* bookmarks = ObjCCast<NSDictionary>([NSPropertyListSerialization
      propertyListWithData:data
                   options:NSPropertyListImmutable
                    format:nullptr
                     error:nullptr]);
  size_t remaining = kMaxBookmarkNodes;
  return SafariChildren(ObjCCast<NSArray>(bookmarks[@"Children"]), 0,
                        remaining);
}
}  // namespace open_desktop
