#ifndef OPEN_AGENTS_LINK_H_
#define OPEN_AGENTS_LINK_H_

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/functional/callback.h"

namespace open_desktop::agents {

// One connected program. Lines of text go both ways.
class Link {
 public:
  virtual ~Link() = default;
  // `line` runs for each line. `closed` runs once, when the peer goes away.
  // Either can destroy this object.
  virtual void Start(base::RepeatingCallback<void(std::string)> line,
                     base::OnceClosure closed) = 0;
  virtual void Send(std::string line) = 0;
  // The program at the other end and the program that started it, as the
  // system reports them.
  virtual base::FilePath program() const = 0;
  virtual base::FilePath parent_program() const = 0;
};

// Accepts connections from this user only.
class Listener {
 public:
  using Accepted = base::RepeatingCallback<void(std::unique_ptr<Link>)>;
  virtual ~Listener() = default;
  // Null when another running browser already serves this folder.
  static std::unique_ptr<Listener> Create(const base::FilePath& folder,
                                          Accepted accepted);
};

}  // namespace open_desktop::agents

#endif  // OPEN_AGENTS_LINK_H_
