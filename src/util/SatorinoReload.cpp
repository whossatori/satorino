// SPDX-License-Identifier: MIT

#include "util/SatorinoReload.hpp"

#include "common/Channel.hpp"
#include "singletons/Settings.hpp"

#include <QCoreApplication>

namespace chatterino::satorino {

ReloadScope::ReloadScope(const std::shared_ptr<Channel> &channel)
    : ReloadScope(getSettings()->satorinoOneReloadMessage.getValue(),
                  [weak = std::weak_ptr<Channel>(channel)](QString text) {
                      if (auto *app = QCoreApplication::instance())
                      {
                          QMetaObject::invokeMethod(
                              app,
                              [weak, text = std::move(text)] {
                                  if (auto target = weak.lock())
                                  {
                                      target->addSystemMessage(text);
                                  }
                              },
                              Qt::QueuedConnection);
                      }
                  })
{
}

}  // namespace chatterino::satorino
