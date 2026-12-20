// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#import "Connections.h"

@interface PRConnectionList : UITableViewController
@end

@interface PRConnectionDetails : UITableViewController
- (instancetype)initWithStore:(PRConnectionStore *)store connection:(PRConnection *)item
                  pairOnEntry:(BOOL)pairOnEntry;
@end

void PREditConnection(UIViewController *owner, PRConnectionStore *store, PRConnection *item,
                      void (^saved)(PRConnection *connection));
void PRRemoveConnection(UIViewController *owner, PRConnectionStore *store, PRConnection *item,
                        void (^removed)(void));
void PRPresentSession(UIViewController *owner, PRConnectionStore *store, PRConnection *item);
void PRCheckHardware(UIViewController *owner);
void PRShowHelp(UIViewController *owner);
