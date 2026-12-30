// Copyright (C) 2022-2026 Ccache contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <ccache/util/types.hpp>

#include <cstdint>
#include <span>

namespace core {

class Serializer
{
public:
  virtual ~Serializer() = default;
  virtual uint32_t serialized_size() const = 0;

  // Pass serialized chunks to receiver synchronously. The spans are only valid
  // during each call. Exceptions from receiver propagate to the caller.
  virtual void serialize(const util::DataReceiver& receiver) = 0;
};

} // namespace core
