import { AdminRoleEditor } from '@/components/admin-role-editor';
import { Redirect } from 'expo-router';
import { useEffect, useState } from 'react';
import { ScrollView, View } from 'react-native';
import { SafeAreaView } from 'react-native-safe-area-context';

import { ThemedText } from '@/components/themed-text';
import { ThemedView } from '@/components/themed-view';
import { Spacing } from '@/constants/theme';
import { useAuth } from '@/hooks/auth';
import { listProfiles, type AdminProfile } from '@/services/admin-management';

export default function AdminManagementScreen() {
  const { user, isLoading } = useAuth();

  if (isLoading) return null;
  if (user?.role !== 'admin') return <Redirect href="/settings" />;

    return <AdminUserList key={user.id} currentUserId={user.id} />;
}

function AdminUserList({ currentUserId }: { currentUserId: string }) {
  const [profiles, setProfiles] = useState<AdminProfile[]>([]);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState(false);

  useEffect(() => {
    let active = true;

    listProfiles()
      .then((rows) => {
        if (active) setProfiles(rows);
      })
      .catch(() => {
        if (active) setError(true);
      })
      .finally(() => {
        if (active) setLoading(false);
      });

    return () => {
      active = false;
    };
  }, []);

  return (
    <ThemedView style={{ flex: 1 }}>
      <SafeAreaView style={{ flex: 1 }}>
        <ScrollView contentContainerStyle={{ padding: Spacing.four, gap: Spacing.three }}>
          <ThemedText type="title">Admin management</ThemedText>
          <ThemedText type="subtitle">Users</ThemedText>

          {loading && <ThemedText>Loading users…</ThemedText>}
          {error && <ThemedText role="alert">Could not load the user list.</ThemedText>}
          {!loading && !error && profiles.length === 0 && (
            <ThemedText>No users found.</ThemedText>
          )}

          {profiles.map((profile) => (
            <View key={profile.id}>
              <ThemedText type="smallBold">
                {profile.full_name?.trim() || profile.id}
              </ThemedText>
              <ThemedText type="small" themeColor="textSecondary">
                {profile.role} · {profile.is_active ? 'Active' : 'Inactive'}
              </ThemedText>
                            <AdminRoleEditor
                profile={profile}
                currentUserId={currentUserId}
                onSaved={(role) =>
                  setProfiles((rows) =>
                    rows.map((row) => (row.id === profile.id ? { ...row, role } : row)),
                  )
                }
              />
            </View>
          ))}
        </ScrollView>
      </SafeAreaView>
    </ThemedView>
  );
}