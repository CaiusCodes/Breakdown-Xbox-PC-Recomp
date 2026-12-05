# Steam Deck setup

The Steam Deck uses the Linux release. It runs natively, so don't set a Proton version for it.

1. Switch to **Desktop Mode**.
2. Download the [Linux release](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases/latest/download/Breakdown-Linux-x64.tar.gz) and extract the **Breakdown** folder somewhere you can write to, for example `~/Games/Breakdown`.
3. Run `Breakdown`, select your copy of the game and click **Import**. Preparing the game takes a few minutes on the Deck and only happens once.
4. In Steam, choose **Games > Add a Non-Steam Game to My Library > Browse** and pick `Breakdown` in the folder.

Breakdown then starts from Game Mode with the Deck's controls. To open the PC settings, hold **View** and press **Menu**. **Exit game** at the bottom of that menu closes Breakdown.

The first launch has to happen in Desktop Mode because setup needs a window. You can also import from a terminal with `./Breakdown --import /path/to/your/copy`.
