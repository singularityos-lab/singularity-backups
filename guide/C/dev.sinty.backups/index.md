---
title: Backups
description: Automatic, versioned backups of your files.
---

## Start

1. Choose where to keep the backups: a disk, a server or an online account.
2. Choose how often to make one.
3. Click **Back Up Now** for the first one.

The first backup copies everything. The next ones copy only what changed, and keep the older versions.

## What is saved

- **Personal Files**: your home folder, with documents, pictures, settings and app data
- **Flatpak Apps**: the installed apps and their data, reinstalled when you restore

Caches and temporary files are left out. Add a folder or a name, such as `node_modules`, to the **Excluded Items** to skip it too.

## Encryption

Encrypted backups need a passphrase to be opened, also by you.

> Keep the passphrase in a safe place. Without it, the backups cannot be read.

## Get a file back

Choose **Browse Backups**, open the date you want, select the files and restore them. If a file still exists, Backups asks before replacing it.

**Verify Backups** checks that the stored files are not damaged.

## Problems

- **The backup disk is not connected**: plug it in. The backup starts again by itself.
- **The destination is full**: remove other files from it, or choose **Change Destination…**.
- **Sign in to the account again**: open **Settings > Online Accounts**.
