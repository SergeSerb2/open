#ifndef OPEN_AUTOMATION_SERVER_H_
#define OPEN_AUTOMATION_SERVER_H_

class ChromeBrowserMainParts;

namespace open_desktop::automation {
void Register(ChromeBrowserMainParts& parts);
bool IsEnabled();
}

#endif  // OPEN_AUTOMATION_SERVER_H_
